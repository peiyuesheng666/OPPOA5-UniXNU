#!/usr/bin/env python3
"""Compile the exact core mapping-proof helper against synthetic page tables."""
import hashlib
import json
import os
import re
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
PATCH = ROOT / 'patches/xnu/current/0002-smem-reserved-page-proof.patch'


def helper():
    added = '\n'.join(line[1:] for line in PATCH.read_text().splitlines()
                      if line.startswith('+') and not line.startswith('+++'))
    begin = added.index('/* PBAM_SMEM_RESERVED_PAGES_BEGIN */')
    end = added.index('/* PBAM_SMEM_RESERVED_PAGES_END */')
    return added[begin:end]


STUB = r'''#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#define TRUE 1
#define FALSE 0
#define PTOV_TABLE_SIZE 8
#define PAGE_MASK page_mask
#define ARM_PGBYTES granule
#define atop(pa) ((pa) / (page_mask + 1))
typedef uint32_t ppnum_t;
typedef struct { uint64_t pa, va, len; } ptov_table_entry;
ptov_table_entry ptov_table[PTOV_TABLE_SIZE];
uint64_t page_mask, granule, gPhysBase, real_phys_size, gVirtBase;
int pbam_smem_carveout_active, kernel_pmap;
uint64_t deny_vm, deny_linear;
ppnum_t deny_linear_pn;
unsigned valid_calls, linear_calls;
int pmap_valid_page(ppnum_t pn) {
    ++valid_calls;
    return deny_vm && pn == atop(deny_vm);
}
ppnum_t pmap_find_phys_nofault(int map, uint64_t va) {
    assert(map == kernel_pmap);
    ++linear_calls;
    if (deny_linear && va == deny_linear)
        return deny_linear_pn ? deny_linear_pn : 123u;
    for (size_t i = 0; i < PTOV_TABLE_SIZE; ++i) {
        if (ptov_table[i].len != 0 &&
            ptov_table[i].len <= UINT64_MAX - ptov_table[i].va &&
            ptov_table[i].len <= UINT64_MAX - ptov_table[i].pa &&
            va >= ptov_table[i].va && va < ptov_table[i].va + ptov_table[i].len) {
            return (ppnum_t)atop(ptov_table[i].pa + (va - ptov_table[i].va));
        }
    }
    return 0u;
}
void reset(void) {
    memset(ptov_table, 0, sizeof(ptov_table));
    pbam_smem_carveout_active = 1;
    gPhysBase = 0x20204000; real_phys_size = 0xde000000;
    gVirtBase = 0xfffffff007004000ULL;
    deny_vm = deny_linear = 0; deny_linear_pn = 0; valid_calls = linear_calls = 0;
}
'''


MAIN = r'''
int main(void) {
    unsigned cases = 0;
#if defined(ARM64_BOARD_CONFIG_PBAM00) && !XNU_MONITOR
    for (unsigned mode = 0; mode < 3; ++mode) {
        page_mask = mode == 0 ? 4095 : 16383;
        granule = mode == 2 ? 16384 : 4096;
        const uint64_t start = 0x86300000, bytes = page_mask == 4095 ? 12288 : 16384;
        reset();
        assert(pbam_smem_reserved_pages(start, bytes));
        assert(valid_calls == bytes/granule && linear_calls == bytes/granule); ++cases;
        reset(); pbam_smem_carveout_active = 0;
        assert(!pbam_smem_reserved_pages(start, bytes) && !valid_calls); ++cases;
        for (unsigned invalid = 0; invalid < 11; ++invalid) {
            reset(); uint64_t p = start, n = bytes;
            if (invalid == 0) n = 0;
            if (invalid == 1) p++;
            if (invalid == 2) n--;
            if (invalid == 3) p = 0x862fc000;
            if (invalid == 4) p = 0x86400000;
            if (invalid == 5) n = 0x100000 + page_mask + 1;
            if (invalid == 6) gPhysBase = 0;
            if (invalid == 7) real_phys_size = 0;
            if (invalid == 8) real_phys_size = UINT64_MAX;
            if (invalid == 9) gPhysBase = start + page_mask + 1;
            if (invalid == 10) real_phys_size = start - gPhysBase + bytes - 1;
            assert(!pbam_smem_reserved_pages(p, n) && !valid_calls && !linear_calls); ++cases;
        }
        for (unsigned slot = 0; slot < PTOV_TABLE_SIZE; ++slot) {
            for (unsigned where = 0; where < 3; ++where) {
                reset();
                /* Full page padding and an entry after empty slots are covered. */
                ptov_table[slot].pa = where == 0 ? start : where == 1 ? start + bytes - 4 : UINT64_MAX - 3;
                ptov_table[slot].len = 8;
                assert(!pbam_smem_reserved_pages(start, bytes) && !valid_calls); ++cases;
            }
        }
        reset();
        ptov_table[0].pa = start - 4096; ptov_table[0].len = 4096;
        ptov_table[7].pa = start + bytes; ptov_table[7].len = 4096;
        assert(pbam_smem_reserved_pages(start, bytes)); ++cases;
        /* Real !ARM_LARGE_MEMORY compact slid physmap (PBAM00 v380/v381):
         * gVirtBase + (start - gPhysBase) lands inside a disjoint slid ptov
         * segment mapping >= 0x91600000 (or < 0x80000000), NOT an alias of start. */
        reset();
        ptov_table[0].pa = 0x91600000ULL;
        ptov_table[0].va = gVirtBase + 0x5fe00000ULL;
        ptov_table[0].len = 0x6cc04000ULL;
        ptov_table[1].pa = 0x2c000000ULL;
        ptov_table[1].va = gVirtBase + 0x0be00000ULL;
        ptov_table[1].len = 0x54000000ULL;
        assert(pbam_smem_reserved_pages(start, bytes)); ++cases;
        /* Slid ptov covers unslid_va, but hardware PTE points to SMEM or wrong PA. */
        for (uint64_t off = 0; off < bytes; off += granule) {
            reset();
            ptov_table[0].pa = 0x91600000ULL;
            ptov_table[0].va = gVirtBase + 0x5fe00000ULL;
            ptov_table[0].len = 0x6cc04000ULL;
            deny_linear = gVirtBase + start - gPhysBase + off;
            deny_linear_pn = (ppnum_t)atop(start + off);
            assert(!pbam_smem_reserved_pages(start, bytes)); ++cases;
            reset();
            ptov_table[0].pa = 0x91600000ULL;
            ptov_table[0].va = gVirtBase + 0x5fe00000ULL;
            ptov_table[0].len = 0x6cc04000ULL;
            deny_linear = gVirtBase + start - gPhysBase + off;
            deny_linear_pn = 123u;
            assert(!pbam_smem_reserved_pages(start, bytes)); ++cases;
        }
        /* Slid ptov VA maps a PA inside board carveout [0x80000000, 0x91600000). */
        reset();
        ptov_table[0].pa = 0x86200000ULL;
        ptov_table[0].va = gVirtBase + (start - gPhysBase);
        ptov_table[0].len = bytes;
        assert(!pbam_smem_reserved_pages(start, bytes)); ++cases;
        /* Overlapping ptov VA entries at unslid_va must be rejected. */
        reset();
        ptov_table[0].pa = 0x91600000ULL;
        ptov_table[0].va = gVirtBase + 0x5fe00000ULL;
        ptov_table[0].len = 0x6cc04000ULL;
        ptov_table[1].pa = 0xa0000000ULL;
        ptov_table[1].va = gVirtBase + 0x5fe00000ULL;
        ptov_table[1].len = 0x20000000ULL;
        assert(!pbam_smem_reserved_pages(start, bytes)); ++cases;
        /* ptov entry VA + len overflow must be rejected. */
        reset();
        ptov_table[2].pa = 0x91600000ULL;
        ptov_table[2].va = UINT64_MAX - 4095ULL;
        ptov_table[2].len = 8192ULL;
        assert(!pbam_smem_reserved_pages(start, bytes) && !valid_calls); ++cases;
        for (uint64_t off = 0; off < bytes; off += granule) {
            reset(); deny_vm = start + off;
            assert(!pbam_smem_reserved_pages(start, bytes)); ++cases;
            reset(); deny_linear = gVirtBase + start - gPhysBase + off;
            assert(!pbam_smem_reserved_pages(start, bytes)); ++cases;
        }
        reset(); gVirtBase = UINT64_MAX - 4095;
        assert(!pbam_smem_reserved_pages(start, bytes) && !linear_calls); ++cases;
    }
#else
    reset();
    assert(!pbam_smem_reserved_pages(0x86300000, 0x4000));
    assert(!valid_calls && !linear_calls); ++cases;
#endif
    printf("PASS %u exact core page-proof cases; synthetic VM/physmap only, not phone mapping or GPU execution\n", cases);
}
'''


class SmemCarveoutGateTests(unittest.TestCase):
    def test_manifest_hash_and_source_path(self):
        manifest = json.loads((PATCH.parent / 'manifest.json').read_text())
        entry, = [e for e in manifest['patches'] if e['file'] == PATCH.name]
        self.assertEqual(entry['sha256'], hashlib.sha256(PATCH.read_bytes()).hexdigest())
        self.assertEqual([f['path'] for f in entry['files']], ['osfmk/arm64/arm_vm_init.c'])

    def test_actual_init_branch_required(self):
        patch = PATCH.read_text()
        self.assertIn('+SECURITY_READ_ONLY_LATE(static boolean_t) pbam_smem_carveout_active = FALSE;', patch)
        marker = patch.index('+\t\tpbam_smem_carveout_active = TRUE;')
        self.assertLess(patch.index('real_avail_end - 0x91600000ULL'), marker)
        self.assertIn('!pbam_smem_carveout_active', helper())

    def test_no_memory_or_transport_side_effects(self):
        body = re.sub(r'/\*.*?\*/', '', helper(), flags=re.S)
        for forbidden in ('phystokv(', 'IOMemoryDescriptor', 'pmap_enter(',
                          'pmap_remove(', 'malloc(', 'OSSynchronizeIO', 'notify(', 'write32('):
            self.assertNotIn(forbidden, body)
        self.assertIn('pmap_valid_page', body)
        self.assertIn('pmap_find_phys_nofault', body)
        self.assertIn('i < PTOV_TABLE_SIZE', body)

    def test_exact_helper_sanitized(self):
        with tempfile.TemporaryDirectory(prefix='pbam-smem-proof-', dir=os.environ.get('TMPDIR')) as tmp:
            source = Path(tmp) / 'proof.c'
            source.write_text(STUB + helper() + MAIN)
            for name, flags in (('board', ['-DARM64_BOARD_CONFIG_PBAM00=1', '-DXNU_MONITOR=0']),
                                ('monitor', ['-DARM64_BOARD_CONFIG_PBAM00=1', '-DXNU_MONITOR=1']),
                                ('other-board', ['-DXNU_MONITOR=0'])):
                exe = str(Path(tmp) / name)
                subprocess.run(['gcc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                                '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                                '-g', '-no-pie', *flags, str(source), '-o', exe], check=True)
                subprocess.run([exe], check=True)


if __name__ == '__main__':
    unittest.main()
