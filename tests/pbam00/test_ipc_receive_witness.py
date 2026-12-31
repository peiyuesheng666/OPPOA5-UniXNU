#!/usr/bin/env python3
"""Compile exact production diagnostic additions with synthetic audit/copyout data."""
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
PATCH = ROOT / 'patches/xnu/current/0001-ipc-copyout-witness.patch'
SOURCE = ROOT / 'drivers/pbam00/iokit/Kernel/PbamUsbSerial.cpp'


def added_lines():
    return '\n'.join(line[1:] for line in PATCH.read_text().splitlines()
                     if line.startswith('+') and not line.startswith('+++'))


def diagnostic_block():
    added = added_lines()
    start = added.index('/* PBAM_IPC_RECEIVE_DIAGNOSTICS_BEGIN */')
    end = added.index('/* PBAM_IPC_RECEIVE_DIAGNOSTICS_END */')
    return added[start:end]


class ReceiveWitnessTests(unittest.TestCase):
    def test_added_source_whitespace(self):
        for number, line in enumerate(PATCH.read_text().splitlines(), 1):
            if line.startswith('+') and not line.startswith('+++'):
                source = line[1:]
                self.assertEqual(source, source.rstrip(), f'Added source trailing whitespace: {number}')
                self.assertIsNone(re.match(r'^ +\t', source), f'Added source space-before-tab: {number}')

    def test_hash_pinned_manifest(self):
        import hashlib
        manifest = json.loads((PATCH.parent / 'manifest.json').read_text())
        self.assertEqual(manifest['patches'][0]['sha256'], hashlib.sha256(PATCH.read_bytes()).hexdigest())
        self.assertEqual([f['path'] for f in manifest['patches'][0]['files']],
                         ['bsd/kern/kern_exec.c', 'osfmk/ipc/mach_msg.c'])

    def test_hook_is_before_body_conversion(self):
        patch = PATCH.read_text()
        hook = patch.index('+\tbool pbam_rx_match')
        context = patch.index(' \t/* Save destination port context')
        self.assertLess(hook, context)
        self.assertIn('ipc_kmsg_get_trailer(kmsg, false)->msgh_audit', patch)

    def test_finish_only_saved_scalars(self):
        added = added_lines()
        self.assertIn('pbam_ipc_rx_finish(pbam_rx_match, mr, pbam_rx_expected, cpout_msg_size, pbam_rx_id);', added)
        finish = diagnostic_block().split('pbam_ipc_rx_finish(', 1)[1]
        self.assertNotIn('kmsg->', finish)
        self.assertNotIn('ikm_header', finish)
        self.assertIn(' /* kmsg freed */'.strip(), PATCH.read_text())

    def test_expected_size_is_saved_before_copyout(self):
        added = added_lines()
        save = added.index('mach_msg_size_t pbam_rx_expected = pbam_rx_match ?')
        self.assertIn('ipc_kmsg_copyout_size(kmsg, map) : 0;', added)
        finish = added.index('pbam_ipc_rx_finish(pbam_rx_match, mr, pbam_rx_expected, cpout_msg_size, pbam_rx_id);')
        self.assertLess(save, finish)
        self.assertNotIn('pbam_ipc_rx_finish(pbam_rx_match, mr, msg_size,', added)

    def test_no_behavioral_override(self):
        diag = diagnostic_block()
        for forbidden in ('copyout(', 'ipc_kmsg_destroy(', 'malloc(', 'mach_msg_send(', 'printf('):
            self.assertNotIn(forbidden, diag)
        self.assertNotIn('pbam_bb_task', diag)
        self.assertNotIn('pbam_sb_task', diag)

    def test_attempt_and_copyout_explicit_not_ui_success(self):
        source = SOURCE.read_text()
        self.assertIn('bb2sb_attempt=%u bbu_attempt=%u', source)
        self.assertIn('ui=unverified', source)
        self.assertIn('emit_ipc_rx();', source)

    def test_exact_helpers_and_status_sanitized(self):
        status = re.search(r'static void emit_ipc_rx\(void\) \{.*?\n\}', SOURCE.read_text(), re.S).group()
        stub = '''#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <pthread.h>
typedef struct { uint32_t val[8]; } audit_token_t;
typedef uint32_t mach_msg_return_t;
typedef uint32_t mach_msg_size_t;
typedef int32_t mach_msg_id_t;
typedef struct { uint32_t fields[6]; } mach_msg_user_header_t;
#define MACH_MSG_SUCCESS 0u
volatile int pbam_bb_pid = 41, pbam_sb_pid = 42;
volatile uint32_t pbam_bb_pidversion = 401, pbam_sb_pidversion = 402;
static char captured[200];
static void pbam_usb_puts(const char *s) { snprintf(captured, sizeof(captured), "%s", s); }
'''
        main = r'''
static void reset(void) {
    pbam_ipc_bb2sb_rx_dequeued = pbam_ipc_bb2sb_rx_copied = 0;
    pbam_ipc_bb2sb_rx_error = pbam_ipc_bb2sb_rx_short = pbam_ipc_bb2sb_rx_last_id = 0;
}
static audit_token_t sender(void) { audit_token_t a = {{0}}; a.val[5] = 41; a.val[7] = 401; return a; }
static audit_token_t receiver(void) { audit_token_t a = {{0}}; a.val[5] = 42; a.val[7] = 402; return a; }
static void *worker(void *arg) {
    (void)arg;
    for (unsigned i = 0; i < 1000; i++) {
        bool match = pbam_ipc_rx_begin(sender(), receiver());
        pbam_ipc_rx_finish(match, 0, 120, 120, 99);
    }
    return NULL;
}
int main(void) {
    unsigned scenarios = 0;
    reset();
    assert(pbam_ipc_rx_begin(sender(), receiver()));
    assert(pbam_ipc_bb2sb_rx_dequeued == 1); scenarios++;
    for (unsigned which = 0; which < 4; which++) {
        audit_token_t s = sender(), r = receiver();
        if (which == 0) s.val[5]++;
        if (which == 1) s.val[7]++;
        if (which == 2) r.val[5]++;
        if (which == 3) r.val[7]++;
        assert(!pbam_ipc_rx_begin(s, r)); scenarios++;
    }
    for (unsigned which = 0; which < 4; which++) {
        if (which == 0) pbam_bb_pid = 0;
        if (which == 1) pbam_sb_pid = 0;
        if (which == 2) pbam_bb_pidversion = 0;
        if (which == 3) pbam_sb_pidversion = 0;
        assert(!pbam_ipc_rx_begin(sender(), receiver())); scenarios++;
        pbam_bb_pid = 41; pbam_sb_pid = 42; pbam_bb_pidversion = 401; pbam_sb_pidversion = 402;
    }
    reset();
    pbam_ipc_rx_finish(false, 0, 120, 120, 1);
    assert(pbam_ipc_bb2sb_rx_copied == 0); scenarios++;
    pbam_ipc_rx_finish(true, 1, 120, 120, 2);
    assert(pbam_ipc_bb2sb_rx_error == 1 && pbam_ipc_bb2sb_rx_copied == 0); scenarios++;
    pbam_ipc_rx_finish(true, 0, 120, 119, 3);
    assert(pbam_ipc_bb2sb_rx_short == 1 && pbam_ipc_bb2sb_rx_copied == 0); scenarios++;
    pbam_ipc_rx_finish(true, 0, 0, 0, 4);
    assert(pbam_ipc_bb2sb_rx_short == 2); scenarios++;
    pbam_ipc_rx_finish(true, 0, 23, 23, 5);
    assert(pbam_ipc_bb2sb_rx_short == 3); scenarios++;
    pbam_ipc_rx_finish(true, 0, 24, 24, 6);
    assert(pbam_ipc_bb2sb_rx_copied == 1 && pbam_ipc_bb2sb_rx_last_id == 6); scenarios++;
    pbam_ipc_rx_finish(true, 0, 120, 184, -1);
    assert(pbam_ipc_bb2sb_rx_copied == 2 && pbam_ipc_bb2sb_rx_last_id == UINT32_MAX); scenarios++;
    emit_ipc_rx();
    assert(strstr(captured, "[IPCRX] dequeued=0 copied=2 error=1 short=3 last_id=4294967295 ui=unverified\n")); scenarios++;
    reset();
    pthread_t threads[8];
    for (unsigned i = 0; i < 8; i++) assert(pthread_create(&threads[i], NULL, worker, NULL) == 0);
    for (unsigned i = 0; i < 8; i++) assert(pthread_join(threads[i], NULL) == 0);
    assert(pbam_ipc_bb2sb_rx_dequeued == 8000 && pbam_ipc_bb2sb_rx_copied == 8000);
    assert(pbam_ipc_bb2sb_rx_error == 0 && pbam_ipc_bb2sb_rx_short == 0); scenarios++;
    printf("PASS %u synthetic scenarios; 8000 concurrent mock receives; UI/phone not tested\n", scenarios);
    return 0;
}
'''
        with tempfile.TemporaryDirectory(prefix='pbam-ipc-test-') as td:
            path = Path(td)
            (path / 'witness.c').write_text(stub + diagnostic_block() + status + main)
            command = ['clang', '-std=c11', '-DARM64_BOARD_CONFIG_PBAM00', '-Wall', '-Wextra', '-Werror',
                       '-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-pthread',
                       str(path / 'witness.c'), '-o', str(path / 'witness')]
            build = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1', UBSAN_OPTIONS='halt_on_error=1')
            run = subprocess.run([str(path / 'witness')], capture_output=True, text=True, env=env)
            print(run.stdout, end='')
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == '__main__':
    unittest.main()
