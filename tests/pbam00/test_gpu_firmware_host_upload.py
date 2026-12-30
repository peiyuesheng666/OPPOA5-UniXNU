"""Fault-injected host upload and real production-handler interoperability."""
import ctypes
import hashlib
import io
import json
import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from scripts.pbam00 import gpu_firmware_upload as upload
from scripts.pbam00 import gpu_firmware_upload_win as win
from scripts.pbam00 import serial_events
with patch.dict(sys.modules, winreg=Mock(), serial_events=serial_events), \
        patch.object(ctypes, 'WinDLL', create=True):
    from scripts.pbam00 import usb_serial_monitor_win as monitor


class Clock:
    def __init__(self):
        self.now = 0
    def __call__(self):
        self.now += .001
        return self.now


class Peer:
    def __init__(self, fault=None, *, fragmented=False):
        self.fault, self.fragmented = fault, fragmented
        self.queue, self.sent, self.installed = [], [], {}
        self.kind = None
        self.buffer = b''
        self.alive = True
    def check_identity(self):
        return self.alive
    def read(self):
        return self.queue.pop(0) if self.queue else b''
    def write(self, payload):
        self.sent.append(payload)
        tokens = payload.decode('ascii').split()
        op = tokens[2]
        if op == 'begin':
            self.kind, self.buffer = tokens[3], b''
        elif op == 'data':
            assert int(tokens[3], 16) == len(self.buffer)
            assert 0 < len(bytes.fromhex(tokens[4])) <= 32
            self.buffer += bytes.fromhex(tokens[4])
        elif op == 'commit':
            assert len(self.buffer) == upload.FIRMWARE[self.kind][1]
            self.installed[self.kind] = self.buffer
            self.kind, self.buffer = None, b''
        active = int(self.kind is not None)
        expected = upload.FIRMWARE[self.kind][1] if active else 0
        ack = (f'[GPU-FW] op={op} errno=0 active={active} received={len(self.buffer)} '
               f'expected={expected} readback=0 execution=unverified\r\n').encode()
        if self.fault:
            ack = self.fault(self, op, ack)
        if ack:
            if self.fragmented:
                self.queue += [ack[:7], ack[7:32], ack[32:]]
            else:
                self.queue.append(ack)
        return len(payload)


class HostUploadTests(unittest.TestCase):
    def setUp(self):
        self.files = {kind: bytes([i + 3]) * n for i, (kind, (_, n)) in enumerate(upload.FIRMWARE.items())}
        pins = {upload.FIRMWARE[k][0]: hashlib.sha256(v).hexdigest() for k, v in self.files.items()}
        ctx = patch.dict(upload.INPUTS, pins)
        ctx.start()
        self.addCleanup(ctx.stop)
        self.raw, self.events = io.BytesIO(), []
    def session(self, peer, **kw):
        return upload.UploadSession(peer, self.raw, self.events.append, clock=Clock(), **kw)
    def test_complete_fragmented_transfer_and_no_payload_in_events(self):
        peer = Peer(fragmented=True)
        result = self.session(peer).upload(self.files)
        self.assertEqual(result['status'], 'WRITE_CLOSE_ACKNOWLEDGED')
        self.assertEqual(peer.installed, self.files)
        self.assertEqual(result['commands'], 1123)
        self.assertEqual(result['committed'], ['pm4', 'pfp'])
        self.assertFalse(result['gpu_execution'])
        self.assertFalse(result['readback'])
        self.assertNotIn(self.files['pm4'][:32].hex(), json.dumps(self.events))
        self.assertTrue(all(len(p) < 128 for p in peer.sent))
        self.assertEqual(self.raw.getvalue().count(b'[GPU-FW]'), 1123)
    def test_wrong_second_pin_sends_nothing(self):
        peer = Peer()
        self.files['pfp'] = b'X' * 16144
        with self.assertRaisesRegex(upload.UploadError, 'pfp'):
            self.session(peer).upload(self.files)
        self.assertFalse(peer.sent)
    def test_stale_or_partial_rx_sends_nothing(self):
        for raw in (b'[GPU-FW] op=status errno=0 active=0 received=0 expected=0 readback=0 execution=unverified\n', b'partial'):
            with self.subTest(raw=raw):
                peer = Peer()
                peer.queue = [raw]
                with self.assertRaises(upload.UploadError):
                    self.session(peer).upload(self.files)
                self.assertEqual(peer.sent, [])
    def test_faults_stop_without_retry_abort_or_next_chunk(self):
        def disappear(peer, op, ack):
            peer.alive = False
            return b''
        cases = [
            ('errno', lambda p,o,a: a.replace(b'errno=0', b'errno=5')),
            ('wrong_op', lambda p,o,a: a.replace(b'op=data', b'op=begin')),
            ('wrong_offset', lambda p,o,a: a.replace(b'received=32', b'received=31')),
            ('wrong_expected', lambda p,o,a: a.replace(b'expected=19572', b'expected=16144')),
            ('wrong_active', lambda p,o,a: a.replace(b'active=1', b'active=0')),
            ('duplicate', lambda p,o,a: a+a),
            ('malformed', lambda p,o,a: a.replace(b'readback=0', b'readback=1')),
            ('unsupported', lambda p,o,a: b'[ERR] unknown cmd\n'),
            ('panic_fragment', lambda p,o,a: b'panic(cpu 0'),
            ('oversized', lambda p,o,a: b'x'*4096+b'y'*4096+b'z'),
            ('timeout', lambda p,o,a: b''),
            ('disconnect', disappear),
        ]
        for name, fault in cases:
            with self.subTest(name=name):
                peer = Peer(lambda p,o,a: fault(p,o,a) if o == 'data' else a)
                with self.assertRaises(upload.UploadError):
                    self.session(peer, command_timeout=.05).upload(self.files)
                self.assertEqual(len(peer.sent), 3)
                self.assertFalse(peer.installed)
    def test_short_write_and_os_error_are_not_retried(self):
        for result in (2, OSError('disconnected')):
            peer = Peer()
            peer.write = Mock(side_effect=result if isinstance(result, Exception) else None, return_value=result)
            with self.assertRaises((upload.UploadError, OSError)):
                self.session(peer).upload(self.files)
            peer.write.assert_called_once_with(b'gpu fw status\r\n')
    def test_oversized_fragmented_line_and_interleaved_diagnostics(self):
        def fault(peer, op, ack):
            if op == 'data':
                peer.queue += [b'x' * 4096, b'x' * 4096, b'x']
                return b''
            return ack
        peer = Peer(fault)
        with self.assertRaisesRegex(upload.UploadError, 'Oversized'):
            self.session(peer).upload(self.files)
        self.assertEqual(len(peer.sent), 3)
        peer = Peer(lambda p,o,a: b'[VBL] tick=42\n' + a + b'[T] partial')
        original = peer.read
        def read():
            chunk = original()
            if chunk.endswith(b'[T] partial'):
                peer.queue.append(b' end\n')
            return chunk
        peer.read = read
        self.assertEqual(self.session(peer).upload(self.files)['committed'], ['pm4', 'pfp'])

    def test_existing_active_transfer_is_left_intact(self):
        peer = Peer(lambda p,o,a: a.replace(b'active=0 received=0 expected=0', b'active=1 received=16 expected=19572'))
        with self.assertRaises(upload.UploadError):
            self.session(peer).upload(self.files)
        self.assertEqual(peer.sent, [b'gpu fw status\r\n'])
    def test_second_file_failure_preserves_first_commit_evidence(self):
        peer = Peer(lambda p,o,a: a.replace(b'errno=0', b'errno=5') if o=='begin' and p.kind=='pfp' else a)
        session = self.session(peer)
        with self.assertRaises(upload.UploadError):
            session.upload(self.files)
        self.assertEqual(session.committed, ['pm4'])
        self.assertEqual(peer.installed, {'pm4': self.files['pm4']})
    def test_session_deadline_limits_transfer(self):
        peer = Peer()
        with self.assertRaisesRegex(upload.UploadError, 'deadline|timeout'):
            self.session(peer, command_timeout=.01, session_timeout=.04).upload(self.files)
        self.assertLess(len(peer.sent), 10)
    def test_cancel_before_status_sends_no_commands(self):
        peer = Peer()
        with self.assertRaisesRegex(upload.UploadError, 'cancelled'):
            self.session(peer, cancelled=lambda: True).upload(self.files)
        self.assertEqual(peer.sent, [])

    def test_cancel_after_unconfirmed_commit_never_claims_success(self):
        peer = Peer()
        session = self.session(peer, cancelled=lambda: bool(peer.installed))
        with self.assertRaisesRegex(upload.UploadError, 'cancelled'):
            session.upload(self.files)
        # Cancellation before consuming the commit ACK cannot claim a confirmed commit.
        self.assertEqual(session.committed, [])
        self.assertEqual(set(peer.installed), {'pm4'})
        self.assertTrue(peer.sent[-1].startswith(b'gpu fw commit'))
        self.assertFalse(any(b'begin pfp' in p for p in peer.sent))

    def test_local_files_and_changed_input_rejection(self):
        with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as folder:
            folder = Path(folder)
            for kind, data in self.files.items():
                (folder/upload.FIRMWARE[kind][0]).write_bytes(data)
            self.assertEqual(upload.load_firmware(folder), self.files)
            (folder/'a530_pfp.fw').write_bytes(b'wrong')
            with self.assertRaises(upload.UploadError):
                upload.load_firmware(folder)


class WindowsAdapterTests(unittest.TestCase):
    def fake_monitor(self):
        m = Mock()
        for name in ('DCB', 'COMMTIMEOUTS', 'GENERIC_READ', 'GENERIC_WRITE', 'OPEN_EXISTING', 'INVALID_HANDLE_VALUE'):
            setattr(m, name, getattr(monitor, name))
        m.find_pbam_com_port.return_value = 'COM29'
        m.k32.CreateFileW.return_value = 123
        return m
    def test_exclusive_open_no_purge_no_automatic_commands(self):
        m = self.fake_monitor()
        serial = win.WindowsSerial(m)
        args = m.k32.CreateFileW.call_args.args
        self.assertEqual(args[:3], ('\\\\.\\COM29', monitor.GENERIC_READ | monitor.GENERIC_WRITE, 0))
        m.k32.WriteFile.assert_not_called()
        m.k32.PurgeComm.assert_not_called()
        self.assertFalse(serial.closed_confirmed)
        serial.close()
        serial.close()
        self.assertTrue(serial.closed_confirmed)
        m.k32.CloseHandle.assert_called_once_with(123)
    def test_failed_close_is_never_reported_as_released(self):
        m = self.fake_monitor()
        serial = win.WindowsSerial(m)
        m.k32.CloseHandle.return_value = 0
        with self.assertRaisesRegex(upload.UploadError, 'CloseHandle failed'):
            serial.close()
        serial.close()  # A no-op must not turn uncertainty into success.
        self.assertFalse(serial.closed_confirmed)
        m.k32.CloseHandle.assert_called_once_with(123)

    def test_wrong_instance_and_owner_conflict_never_write(self):
        for port, handle in [(None, 123), ('COM29', monitor.INVALID_HANDLE_VALUE)]:
            m = self.fake_monitor()
            m.find_pbam_com_port.return_value = port
            m.k32.CreateFileW.return_value = handle
            with self.assertRaises(upload.UploadError):
                win.WindowsSerial(m)
            m.k32.WriteFile.assert_not_called()
    def test_setup_failure_closes_once(self):
        for name in ('GetCommState', 'SetCommState', 'SetCommTimeouts', 'EscapeCommFunction'):
            m = self.fake_monitor()
            getattr(m.k32, name).return_value = 0
            with self.assertRaises(upload.UploadError):
                win.WindowsSerial(m)
            m.k32.CloseHandle.assert_called_once_with(123)
            m.k32.WriteFile.assert_not_called()
    def test_changed_live_instance_closes_before_setup(self):
        m = self.fake_monitor()
        m.find_pbam_com_port.side_effect = ['COM29', 'COM31']
        with self.assertRaises(upload.UploadError):
            win.WindowsSerial(m)
        m.k32.GetCommState.assert_not_called()
        m.k32.CloseHandle.assert_called_once_with(123)


class NativeRoundEvidenceTests(unittest.TestCase):
    def test_failed_session_retains_raw_and_partial_commit_state(self):
        peer = Peer(lambda p,o,a: b'panic(cpu 0: fault\n')
        peer.port, peer.close = 'COM29', Mock()
        with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as directory:
            evidence = Path(directory)
            files = {k: bytes(n) for k, (_, n) in upload.FIRMWARE.items()}
            pins = {upload.FIRMWARE[k][0]: hashlib.sha256(v).hexdigest() for k,v in files.items()}
            with patch.object(win, 'WindowsSerial', return_value=peer), patch.dict(upload.INPUTS, pins):
                result = win.run(files, evidence, Mock())
            self.assertEqual(result['status'], 'FAILED')
            self.assertEqual(peer.sent, [b'gpu fw status\r\n'])
            self.assertEqual((evidence/'rx.raw.log').read_bytes(), b'panic(cpu 0: fault\n')
            self.assertEqual(json.loads((evidence/'summary.json').read_text())['committed'], [])
            peer.close.assert_called_once()

    def test_attempt_reporting_success_failure_timeout_and_launch_error(self):
        with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as directory:
            evidence = Path(directory)
            for outcome in (Mock(returncode=0, stdout=b'ok', stderr=b''),
                            Mock(returncode=2, stdout=b'', stderr=b'failed'),
                            subprocess.TimeoutExpired('wsl.exe', 30, output=b'partial', stderr=b'timeout'),
                            OSError('WSL unavailable')):
                summary = {'status': 'FAILED', 'committed': ['pm4'], 'error': 'disconnected'}
                with patch.object(win, 'ROOT', evidence.parent), \
                        patch.object(win, 'wsl_project_path', return_value='/mnt/c/project'), \
                        patch.object(win.subprocess, 'run', side_effect=outcome if isinstance(outcome, Exception) else None,
                                     return_value=outcome) as call:
                    ok = win.record_result(evidence, summary)
                self.assertEqual(ok, not isinstance(outcome, Exception) and outcome.returncode == 0)
                args = call.call_args
                self.assertEqual(args.args[0][:4], ['wsl.exe', '-d', 'Ubuntu-22.04', '--'])
                self.assertEqual(args.kwargs['timeout'], 30)
                self.assertEqual(args.args[0][-2], '/mnt/c/project/UniXNU-pbam00/scripts/report.py')
                self.assertIn('commit=pm4', args.args[0][-1])
                self.assertEqual(json.loads((evidence/'summary.json').read_text())['report_recorded'], ok)
                self.assertTrue((evidence/'report.rc').is_file())
                if isinstance(outcome, subprocess.TimeoutExpired):
                    self.assertEqual((evidence/'report.stdout').read_bytes(), b'partial')


@unittest.skipUnless(os.environ.get('PBAM_ADRENO_LOCAL_FIRMWARE'), 'local pinned inputs not supplied')
class ProductionHandlerInteropTests(unittest.TestCase):
    def test_python_sender_against_cpp_handler_and_vfs(self):
        # Compile the actual kernel handler and production upload/VFS class;
        # reuse only host vnode/allocator mocks, replacing their test main.
        source = (ROOT/'drivers/pbam00/iokit/Kernel/PbamUsbSerial.cpp').read_text()
        parsers = source[source.index('static bool str_eq('):source.index('static bool parse_u32_dec(')]
        begin = source.index('static void handle_gpu_firmware(')
        handler = source[begin:source.index('// Read the GCC graphics page only.', begin)]
        fixture = ROOT/'tests/pbam00/adreno_firmware_upload.cpp'
        adapter = r'''
#include <iostream>
int main() {
    reset(); std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back()=='\r') line.pop_back();
        if (line.empty()) continue;
        assert(line.rfind("gpu fw ",0)==0);
        std::cout << command(line.substr(7)) << std::flush;
    }
    assert(reads==0 && writes==2 && closes==2 && live.empty());
    assert(disk[0].size()==19572 && disk[1].size()==16144);
}
'''
        code = '#define main fixture_tests_main\n#include "'+str(fixture)+'"\n#undef main\n'+parsers+handler+adapter
        with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR'), prefix='gpu-host-interop-') as tmp:
            cpp, exe = Path(tmp)/'peer.cpp', Path(tmp)/'peer'
            cpp.write_text(code)
            subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-Wno-deprecated-declarations',
                            '-fsanitize=address,undefined','-fno-omit-frame-pointer','-g',str(cpp),'-lcrypto','-o',str(exe)], check=True)
            peer = subprocess.Popen([str(exe)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, bufsize=0)
            class Transport:
                def check_identity(self):
                    return peer.poll() is None
                def write(self, payload):
                    return peer.stdin.write(payload)
                def read(self):
                    if select.select([peer.stdout], [], [], .02)[0]:
                        data = os.read(peer.stdout.fileno(),4096)
                        if not data:
                            raise upload.UploadError('Host C++ peer closed')
                        return data
                    return b''
            try:
                files = upload.load_firmware(Path(os.environ['PBAM_ADRENO_LOCAL_FIRMWARE']))
                result = upload.UploadSession(Transport(), io.BytesIO(), lambda e: None).upload(files)
                self.assertEqual(result['committed'], ['pm4', 'pfp'])
                peer.stdin.close()
                self.assertEqual(peer.wait(timeout=5), 0, peer.stderr.read().decode())
            finally:
                if peer.poll() is None:
                    peer.kill()
                    peer.wait()
                for stream in (peer.stdin, peer.stdout, peer.stderr):
                    stream.close()


if __name__ == '__main__':
    unittest.main(verbosity=2)
