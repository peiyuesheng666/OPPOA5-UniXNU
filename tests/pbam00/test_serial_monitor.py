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
            for tag, native in [('v371', False), ('v372', True), ('v373', True), ('v374', True), ('v375', True), ('v377', True), ('v378', True), ('v379', True), ('v380', True), ('v381', False)]:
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
