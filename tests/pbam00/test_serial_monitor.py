import ctypes
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import MagicMock, Mock, patch

from scripts.pbam00 import serial_events

with patch.dict(sys.modules, winreg=Mock(), serial_events=serial_events), \
        patch.object(ctypes, 'WinDLL', create=True):
    from scripts.pbam00 import usb_serial_monitor_win as monitor


class MonitorTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.log = Path(tmp.name) / 'serial.log'
        self.cmd = self.log.with_suffix('.cmd')
        self.stop = [False]
        self.k = Mock()
        for ctx in [patch.object(monitor, 'k32', self.k),
                    patch.object(ctypes, 'get_last_error', return_value=995, create=True),
                    patch.object(monitor, 'time', Mock(monotonic=Mock(side_effect=range(100))))]:
            ctx.start()
            self.addCleanup(ctx.stop)

    def test_exact_live_serial_can_reuse_baseline_com_number(self):
        key = MagicMock()
        with patch.object(monitor, 'locate_node', return_value=0) as locate, \
                patch.object(monitor.winreg, 'OpenKey', return_value=key), \
                patch.object(monitor.winreg, 'QueryValueEx', return_value=('COM29', monitor.winreg.REG_SZ)), \
                patch.object(monitor, 'list_com_ports', return_value={'COM29': r'\Device\USBSER000'}):
            self.assertEqual(monitor.find_pbam_com_port({'COM29'}), 'COM29')
            locate.return_value = 1
            self.assertIsNone(monitor.find_pbam_com_port({'COM29'}))

    def test_retry_then_passive_reconnect(self):
        self.k.CreateFileW.side_effect = [monitor.INVALID_HANDLE_VALUE, 1, 2]
        chunks = iter([b'pan', b'ic(cpu 0', None, b'new session\r\n'])

        def read(handle, buf, size, count, overlapped):
            chunk = next(chunks)
            if chunk is None:
                self.cmd.write_text('tap 360 760\n')
                return False
            buf.value = chunk
            count._obj.value = len(chunk)
            if handle == 2:
                self.stop[0] = True
            return True

        self.k.ReadFile.side_effect = read
        result = {'bytes': 0}
        ports = ['COM29'] * 5 + [None] + ['COM31'] * 3
        with patch.object(monitor, 'find_pbam_com_port', side_effect=ports):
            monitor.watch_boot(set(), self.log, self.stop, result, trace=True)
        self.assertTrue(result['panic'])
        self.assertEqual(len(result['sessions']), 3)
        self.assertEqual(self.k.CreateFileW.call_args.args[1], monitor.GENERIC_READ)
        self.k.WriteFile.assert_not_called()
        self.assertTrue(self.cmd.exists())
        self.assertEqual(self.log.read_bytes(), b'panic(cpu 0new session\r\n')
        self.assertEqual(result['bytes'], self.log.stat().st_size)
        self.assertIn('USB_RX+11 OPEN: COM31 passive=True', self.log.with_suffix('.events').read_text())

    def test_panel_control_keeps_native_edge(self):
        self.stop[0] = True  # Exercise setup without transmitting anything.
        with patch.object(monitor, 'find_pbam_com_port', return_value='COM29'), \
                patch.object(monitor, 'TouchCapture') as capture:
            for tag, native in [('v371', False), ('v372', True), ('v373', True), ('v374', True), ('v375', True), ('v377', True), ('v378', True), ('v379', True), ('v380', True), ('v381', True), ('v382', False)]:
                capture.reset_mock()
                log = self.log.with_name(f'{tag}-usb-serial.log')
                monitor.capture_serial('COM29', log, self.stop, v370_trace=True)
                capture.assert_called_with(native_edge=native)
        self.k.WriteFile.assert_not_called()

    def test_initial_passive_monitor_never_writes_or_consumes_dropfile(self):
        self.cmd.write_text('gpu fw begin pm4\n')
        def read(handle, buf, size, count, overlapped):
            buf.value = b'boot\n'
            count._obj.value = 5
            self.stop[0] = True
            return True
        self.k.ReadFile.side_effect = read
        result = {'bytes': 0}
        with patch.object(monitor, 'find_pbam_com_port', return_value='COM29'):
            monitor.watch_boot(set(), self.log, self.stop, result, trace=True, passive=True)
        self.assertEqual(self.k.CreateFileW.call_args.args[1], monitor.GENERIC_READ)
        self.k.WriteFile.assert_not_called()
        self.assertTrue(self.cmd.exists())
        self.assertEqual(self.log.read_bytes(), b'boot\n')
        self.k.CloseHandle.assert_called_once()

    def test_short_write_keeps_raw_rx(self):
        self.cmd.write_text('hid\nfb\n')

        def read(handle, buf, size, count, overlapped):
            if not self.k.WriteFile.called:
                count._obj.value = 0
                return True
            buf.value = b'boot\n'
            count._obj.value = 5
            self.stop[0] = True
            return True

        self.k.ReadFile.side_effect = read
        with patch.object(monitor, 'find_pbam_com_port', return_value='COM29'):
            result = monitor.capture_serial('COM29', self.log, self.stop)
        self.k.WriteFile.assert_called_once()
        self.assertIn('hid: 0/5', result['tx_error'])
        self.assertEqual(self.log.read_bytes(), b'boot\n')
        self.assertIn('TX_ERROR', self.log.with_suffix('.events').read_text())

    def run_gpu_session(self, *, tag='v381', native=True, trace=True,
                        passive=False, fault=None):
        """Win32 I/O simulation on disk; never connects to a physical port."""
        self.log = self.log.with_name(f'{tag}-usb-serial.log')
        self.cmd = self.log.with_suffix('.cmd')
        clock = [0.0]
        chunks = []
        transmitted = []

        def write(handle, payload, size, count, overlapped):
            command = payload.decode('ascii').strip()
            transmitted.append(command)
            count._obj.value = size
            if command == 't':
                chunks.append(b'[TOUCH] trace ON\r\n'
                              b'[PBAM00] HID:rdy=1 drv=1 err=0\r\n')
            elif command == 'tune 36':
                chunks.append(b'[TUNE] set 0x36\r\n' if native else
                              b'[TUNE] set 0x37\r\n')
            elif command == 'gpu smem':
                if fault == 'short_write':
                    count._obj.value = size - 1
                elif fault == 'panic':
                    chunks.append(b'panic(cpu 0')  # No newline.
                elif fault == 'manual':
                    self.cmd.write_text('s\n')
                elif fault not in ('timeout', 'disconnect'):
                    chunks.append(b'[SMEM] mapping_rc=0 execution=unverified\r\n')
            elif command == 'gpu smd':
                chunks.append(b'[SMD] ownership=unproven\r\n')
            elif command == 'gpu':
                chunks.append(b'[GPU-PWR] read_only=1 execution=unverified\r\n')
            elif command == 'fb' or (command == 's' and fault == 'manual'):
                self.stop[0] = True
            return True

        def read(handle, buf, size, count, overlapped):
            clock[0] += 0.3
            if fault == 'disconnect' and 'gpu smem' in transmitted:
                return False
            chunk = chunks.pop(0) if chunks else b''
            buf.value = chunk
            count._obj.value = len(chunk)
            if clock[0] >= 16:
                self.stop[0] = True
            return True

        self.k.WriteFile.side_effect = write
        self.k.ReadFile.side_effect = read
        with patch.object(monitor, 'time', Mock(monotonic=lambda: clock[0])), \
                patch.object(monitor, 'find_pbam_com_port', return_value='COM29'):
            result = monitor.capture_serial('COM29', self.log, self.stop,
                                            send_cmd='t', v370_trace=trace,
                                            passive=passive)
        return transmitted, result

    def test_v381_gpu_queue_precedes_fb_and_preserves_rx(self):
        commands, result = self.run_gpu_session()
        self.assertEqual(commands, ['t', 'tune 36', 'gpu smem', 'gpu smd', 'gpu', 'fb'])
        self.assertEqual(result['gpu_capture']['status'], 'completed')
        self.assertFalse(result['gpu_capture']['gpu_execution_verified'])
        raw = self.log.read_bytes()
        self.assertEqual(result['bytes'], len(raw))
        self.assertIn(b'[SMEM] mapping_rc=0 execution=unverified\r\n', raw)
        classified = self.log.with_suffix('.events').read_text()
        for kind in ('GPU_SMEM', 'GPU_SMD', 'GPU_POWER'):
            self.assertIn(kind + ':', classified)
        self.k.CloseHandle.assert_called_once()

    def test_v381_gpu_requires_native_ack_and_exact_audited_mode(self):
        for args in ({'native': False}, {'tag': 'v380'}, {'tag': 'v382'},
                     {'trace': False}, {'passive': True}):
            with self.subTest(args=args):
                self.stop[0] = False
                self.k.reset_mock()
                commands, result = self.run_gpu_session(**args)
                self.assertFalse(any(cmd.startswith('gpu') for cmd in commands))
                if args.get('passive'):
                    self.assertEqual(commands, [])
                    self.assertEqual(self.k.CreateFileW.call_args.args[1],
                                     monitor.GENERIC_READ)
                if args == {'native': False}:
                    self.assertEqual(result['gpu_capture']['attempted'], [])

    def test_v381_gpu_fail_closed_on_panic_short_write_and_disconnect(self):
        for fault, status in (('panic', 'panic'), ('short_write', 'tx_error'),
                              ('disconnect', 'disconnected')):
            with self.subTest(fault=fault):
                self.stop[0] = False
                self.k.reset_mock()
                commands, result = self.run_gpu_session(fault=fault)
                self.assertEqual(commands, ['t', 'tune 36', 'gpu smem'])
                self.assertEqual(result['gpu_capture']['status'], status)
                if fault == 'panic':
                    self.assertTrue(result['panic'])
                    self.assertTrue(self.log.read_bytes().endswith(b'panic(cpu 0'))
                self.k.CloseHandle.assert_called_once()

    def test_v381_gpu_timeout_never_resends_or_advances(self):
        commands, result = self.run_gpu_session(fault='timeout')
        self.assertEqual([x for x in commands if x.startswith('gpu')], ['gpu smem'])
        self.assertEqual(result['gpu_capture']['status'], 'response_timeout')

    def test_v381_manual_command_cancels_gpu_and_auto_fb(self):
        commands, result = self.run_gpu_session(fault='manual')
        self.assertEqual(commands, ['t', 'tune 36', 'gpu smem', 's'])
        self.assertEqual(result['gpu_capture']['status'], 'manual_command')
        self.assertFalse(self.cmd.exists())

    def test_v381_passive_reconnect_never_replays_gpu_queue(self):
        clock = [0.0]
        commands = []

        def write(handle, payload, size, count, overlapped):
            commands.append(payload.decode('ascii').strip())
            count._obj.value = size
            return True

        def read(handle, buf, size, count, overlapped):
            clock[0] += 1
            if handle == 1:
                if 'gpu smem' in commands:
                    return False
                chunk = b'[TOUCH] trace ON\n[TUNE] set 0x36\n'
            else:
                chunk = b'[TUNE] set 0x36\n[SMEM] mapping_rc=0\n'
                self.stop[0] = True
            buf.value = chunk
            count._obj.value = len(chunk)
            return True

        self.log = self.log.with_name('v381-usb-serial.log')
        self.k.CreateFileW.side_effect = [1, 2]
        self.k.ReadFile.side_effect = read
        self.k.WriteFile.side_effect = write
        result = {'bytes': 0}
        with patch.object(monitor, 'time', Mock(monotonic=lambda: clock[0])), \
                patch.object(monitor, 'find_pbam_com_port', return_value='COM29'):
            monitor.watch_boot(set(), self.log, self.stop, result, trace=True)
        self.assertEqual(commands, ['t', 'tune 36', 'gpu smem'])
        self.assertEqual(len(result['sessions']), 2)
        self.assertEqual(self.k.CreateFileW.call_args.args[1], monitor.GENERIC_READ)
        self.assertNotIn('gpu_capture', result['sessions'][1])
