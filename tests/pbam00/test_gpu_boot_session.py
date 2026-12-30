"""Exercise the production boot/uploader ownership coordinator without devices."""
import hashlib
from pathlib import Path
import runpy
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch
from scripts.pbam00 import gpu_boot_session as boot
from scripts.pbam00 import gpu_firmware_upload as core
from scripts.pbam00 import gpu_firmware_upload_win as upload
from tests.pbam00.test_gpu_firmware_host_upload import Clock, Peer


class BootOwnershipTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        (self.root/'out/test-logs').mkdir(parents=True)
        self.folder = self.root/'out/test-logs/boot/upload'
        self.files = {kind: bytes([i+6])*n for i,(kind,(_,n)) in enumerate(core.FIRMWARE.items())}
        pins = {core.FIRMWARE[k][0]: hashlib.sha256(v).hexdigest() for k,v in self.files.items()}
        for p in (patch.dict(core.INPUTS,pins),patch.object(upload,'ROOT',self.root)):
            p.start();self.addCleanup(p.stop)
        self.stop = [False]
        self.result = {'bytes':0}
        self.monitor = Mock()
        self.monitor.find_pbam_com_port.return_value = 'COM29'
        self.peer = Peer()
        self.peer.port='COM29'
        self.peer.closed_confirmed=False
        self.owner=False
        def opened(monitor):
            self.assertFalse(self.owner)
            self.owner=True
            return self.peer
        def close():
            self.owner=False
            self.peer.closed_confirmed=True
        self.peer.close=Mock(side_effect=close)
        self.serial=patch.object(upload,'WindowsSerial',side_effect=opened)
        self.serial.start();self.addCleanup(self.serial.stop)
        def recorded(folder,summary):
            self.assertFalse(self.owner)
            summary['report_recorded']=True
            return True
        self.report=Mock(side_effect=recorded)
        p=patch.object(upload,'record_result',self.report)
        p.start();self.addCleanup(p.stop)
        def passive(*args,**kw):
            self.assertFalse(self.owner)
            self.assertTrue(kw['passive'])
            self.assertFalse(kw['trace'])
        self.monitor.watch_boot.side_effect=passive
    def run_boot(self,**kw):
        boot.watch_boot_with_upload(set(),self.root/'serial.log',self.stop,self.result,
            files=self.files,evidence=self.folder,monitor=self.monitor,
            clock=Clock(),sleep=lambda seconds:None,**kw)
    def test_full_production_upload_closes_before_reporting_and_passive_owner(self):
        self.run_boot()
        installed=self.result['gpu_firmware_install']
        self.assertEqual(installed['status'],'WRITE_CLOSE_ACKNOWLEDGED')
        self.assertTrue(installed['com_closed'])
        self.assertEqual(installed['committed'],['pm4','pfp'])
        self.assertEqual(len(self.peer.sent),1123)
        self.assertEqual(self.result['bytes'],(self.folder/'rx.raw.log').stat().st_size)
        self.report.assert_called_once()
        self.monitor.watch_boot.assert_called_once()
    def test_failed_upload_never_retries_and_followup_is_passive(self):
        self.peer.fault=lambda p,o,a:a.replace(b'errno=0',b'errno=5')
        self.run_boot()
        self.assertEqual(self.result['gpu_firmware_install']['status'],'FAILED')
        self.assertTrue(self.result['gpu_firmware_install']['com_closed'])
        self.assertEqual(self.peer.sent,[b'gpu fw status\r\n'])
        self.monitor.watch_boot.assert_called_once()
        self.report.assert_called_once()
    def test_uncertain_close_prevents_another_com_owner(self):
        self.peer.close.side_effect=core.UploadError('CloseHandle failed')
        # The complete transfer does not imply successful handle release.
        self.report.side_effect=None
        self.report.return_value=True
        self.run_boot()
        self.assertEqual(self.result['gpu_firmware_install']['status'],'FAILED')
        self.assertFalse(self.result['gpu_firmware_install']['com_closed'])
        self.assertIn('release not confirmed',self.result['error'])
        self.monitor.watch_boot.assert_not_called()
        self.assertEqual(len(self.peer.sent),1123)
    def test_cancel_during_open_sends_no_commands_or_followup(self):
        def cancel_on_open(monitor):
            self.owner=True
            self.stop[0]=True
            return self.peer
        with patch.object(upload,'WindowsSerial',side_effect=cancel_on_open):
            self.run_boot()
        self.assertEqual(self.peer.sent,[])
        self.assertIn('cancelled',self.result['gpu_firmware_install']['error'])
        self.assertTrue(self.result['gpu_firmware_install']['com_closed'])
        self.report.assert_called_once()
        self.monitor.watch_boot.assert_not_called()
    def test_bad_pin_never_discovers_or_opens_port(self):
        self.files['pfp']=b'wrong'
        with self.assertRaises(core.UploadError):self.run_boot()
        self.monitor.find_pbam_com_port.assert_not_called()
        self.monitor.watch_boot.assert_not_called()
        self.peer.close.assert_not_called()
    def test_no_port_deadline_and_preexisting_stop_do_not_attempt_upload(self):
        self.monitor.find_pbam_com_port.return_value=None
        self.run_boot(duration=3)
        self.assertEqual(self.result['gpu_firmware_install']['status'],'NOT_ATTEMPTED')
        self.assertFalse(self.folder.exists())
        self.report.assert_not_called()
        self.monitor.find_pbam_com_port.reset_mock()
        self.stop[0]=True
        self.run_boot()
        self.monitor.find_pbam_com_port.assert_not_called()
    def test_baseline_is_forwarded_and_deadline_not_extended_by_failure(self):
        # Port opens late: less than the minimum bounded command timeout remains.
        times=iter([0,1,2.5])
        boot.watch_boot_with_upload({'COM25'},self.root/'serial.log',self.stop,self.result,
            files=self.files,evidence=self.folder,monitor=self.monitor,duration=3,
            clock=lambda:next(times),sleep=lambda seconds:None)
        self.monitor.find_pbam_com_port.assert_called_once_with({'COM25'})
        self.assertFalse(self.folder.exists())
        self.report.assert_not_called()


class RunnerOptionGates(unittest.TestCase):
    def run_options(self,tag,options,firmware_failure=None):
        path=Path(__file__).resolve().parents[2]/'scripts/pbam00/single_boot_v369_win.py'
        fake_monitor=Mock()
        with patch.dict(sys.modules,usb_serial_monitor_win=fake_monitor,
                        gpu_firmware_upload=core,gpu_boot_session=boot), \
             patch.object(sys,'argv',[str(path),'unused.img',tag,*options]), \
             patch.object(core,'load_firmware',side_effect=firmware_failure) as load, \
             patch('subprocess.run') as subprocess_run:
            with self.assertRaises((SystemExit,core.UploadError)):
                runpy.run_path(str(path),run_name='__main__')
            subprocess_run.assert_not_called()
            return load.call_count
    def test_attendance_required_before_firmware_or_device_access(self):
        self.assertEqual(self.run_options('v377',['--upload-gpu-firmware']),0)
    def test_upload_is_rejected_for_old_protocol_before_loading_private_inputs(self):
        self.assertEqual(self.run_options('v375',['--attended','--upload-gpu-firmware']),0)
    def test_v377_validates_private_input_before_any_device_access(self):
        self.assertEqual(self.run_options('v377',['--attended','--upload-gpu-firmware'],
                                         core.UploadError('bad firmware pin')),1)

if __name__=='__main__':unittest.main()
