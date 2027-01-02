"""Host-only v380 gates and runner reachability; never open a phone or serial."""
import copy
import hashlib
import json
from pathlib import Path
import runpy
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch
from scripts.pbam00 import phone_candidate as candidate

ROOT = Path(__file__).resolve().parents[2]

class V380CandidateTests(unittest.TestCase):
    folder_name = candidate._V380_FOLDER
    version_pins = candidate._V380
    audit_name = 'v380-final-candidate-audit.json'
    extended_name = 'extended-final-audit-r2.json'

    def extra_evidence(self):
        pass

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.folder = self.root / self.folder_name
        self.folder.mkdir(parents=True)
        self.image = self.root / 'out/test-logs/corrected/sec-uefi-boot.img'
        self.image.parent.mkdir()
        self.image.write_bytes(b'SYNTHETIC_HOST_CANDIDATE_NOT_A_PHONE_IMAGE')
        boot = hashlib.sha256(self.image.read_bytes()).hexdigest()
        self.audit = {'passed':True, 'boot_sha256':boot, 'kernel_sha256':'synthetic-kernel',
                      'resident_spans_verified':65, 'work_fstype':'ext4',
                      'flags':{k:{'value':v} for k,v in
                               [('_pbam_irq_diag_enabled',0),('_pbam_exec_diag_enabled',0),
                                ('_pbam_compact_diag_enabled',1)]}}
        self.extended = {'status':'PASS', 'flashed':False, 'cpu_roots_machine_code_preserved':True,
                         'iphone_x_gesture_and_smem_properties':'PASS',
                         'ipc_markers_in_final_kernel':'PASS', 'protected_source_hashes_verified':266,
                         'embedded_adt':{'passed':True,'boot_sha256':boot,'phone_tested':False},
                         'hooks':[{'symbol':s, 'kernel_instruction_verified':True,
                                   'symbol_target_verified':True,'compiled_count_verified':True,
                                   'compiled_row_prefix_count':1,'compiled_stub_count':1}
                                  for s in ['_panic','_panic_with_thread_kernel_state']]}
        self.pins = {'boot':boot, 'kernel':'synthetic-kernel'}
        self.extra_evidence()
        self.write_evidence()
        self.patch = patch.dict(self.version_pins, self.pins)
        self.patch.start(); self.addCleanup(self.patch.stop)

    def write_evidence(self):
        for name,key,value in [(self.audit_name,'audit',self.audit),
                               (self.extended_name,'extended',self.extended)]:
            data=json.dumps(value,indent=2).encode()
            (self.folder/name).write_bytes(data)
            self.pins[key]=hashlib.sha256(data).hexdigest()

    def load(self):
        return candidate.load_v380_audit(self.root,self.image)

    def test_valid_corrected_local_artifact_without_rebuild_or_device(self):
        with patch('subprocess.run') as command:
            audit,normal,extended=self.load()
        command.assert_not_called()
        self.assertEqual(audit,self.audit)
        self.assertEqual(normal,self.folder_name+'/'+self.audit_name)
        self.assertEqual(extended,self.folder_name+'/'+self.extended_name)

    def test_superseded_or_modified_image_rejected(self):
        self.image.write_bytes(b'OLD_FAILED_V380')
        with self.assertRaises(candidate.CandidateError):self.load()

    def test_missing_or_changed_evidence_rejected(self):
        for name in [self.audit_name,self.extended_name]:
            path=self.folder/name;original=path.read_bytes()
            path.write_bytes(original+b' ')
            with self.assertRaises(candidate.CandidateError):self.load()
            path.unlink()
            with self.assertRaises(FileNotFoundError):self.load()
            path.write_bytes(original)

    def test_image_and_evidence_symlink_escape_rejected(self):
        with tempfile.TemporaryDirectory() as external:
            target=Path(external)/self.image.name;target.write_bytes(self.image.read_bytes())
            self.image.unlink();self.image.symlink_to(target)
            with self.assertRaises(candidate.CandidateError):self.load()
            self.image.unlink();self.image.write_bytes(target.read_bytes())
            evidence=self.folder/self.audit_name
            target=Path(external)/evidence.name;target.write_bytes(evidence.read_bytes())
            evidence.unlink();evidence.symlink_to(target)
            with self.assertRaises(candidate.CandidateError):self.load()

    def test_bad_semantic_gates_even_with_synthetic_updated_pins(self):
        original_audit=copy.deepcopy(self.audit);original_extended=copy.deepcopy(self.extended)
        cases=[('audit','passed',False),('audit','resident_spans_verified',64),
               ('audit','work_fstype','tmpfs'),('audit','kernel_sha256','wrong'),
               ('extended','status','FAIL'),('extended','flashed',True),
               ('extended','cpu_roots_machine_code_preserved',False),
               ('extended','ipc_markers_in_final_kernel','MISSING'),
               ('extended','iphone_x_gesture_and_smem_properties','FAIL'),
               ('extended','protected_source_hashes_verified',265)]
        for which,key,value in cases:
            with self.subTest(which=which,key=key):
                self.audit=copy.deepcopy(original_audit);self.extended=copy.deepcopy(original_extended)
                getattr(self,which)[key]=value;self.write_evidence()
                with patch.dict(self.version_pins,self.pins),self.assertRaises(candidate.CandidateError):self.load()
        for mode in range(7):
            with self.subTest(mode=mode):
                self.audit=copy.deepcopy(original_audit);self.extended=copy.deepcopy(original_extended)
                if mode==0:self.audit['flags']['_pbam_irq_diag_enabled']['value']=1
                if mode==1:self.audit['flags']['_pbam_compact_diag_enabled']['value']=0
                if mode==2:self.extended['embedded_adt']['phone_tested']=True
                if mode==3:self.extended['hooks'][0]['compiled_count_verified']=False
                if mode==4:self.extended['hooks'][0]['compiled_stub_count']=2
                if mode==5:self.extended['hooks'][1]['symbol']='_panic'
                if mode==6:self.extended['hooks']=None
                self.write_evidence()
                with patch.dict(self.version_pins,self.pins),self.assertRaises(candidate.CandidateError):self.load()

class RunnerReachabilityTests(unittest.TestCase):
    def test_v380_calls_local_gate_before_any_device_or_serial_operation(self):
        path=ROOT/'scripts/pbam00/single_boot_v369_win.py'
        stop=RuntimeError('STOP_AT_LOCAL_V380_GATE')
        monitor=Mock();loader=Mock(side_effect=stop)
        # The helper aborts before a Windows filesystem/USB operation. Windows
        # path objects are mocked so this executes under required Ubuntu WSL.
        fake_path=Mock();fake_path.name='sec-uefi-boot.img'
        fake_path.is_relative_to.return_value=True
        fake_path.__truediv__=Mock(return_value=fake_path)
        fake_path.resolve.return_value=fake_path
        fake_path.exists.return_value=False
        fake_path.with_suffix.return_value=fake_path
        with patch.dict(sys.modules,usb_serial_monitor_win=monitor,
                        gpu_firmware_upload=Mock(),gpu_boot_session=Mock(),
                        phone_candidate=Mock(load_v380_audit=loader)), \
             patch.object(sys,'argv',[str(path),'candidate/sec-uefi-boot.img','v380','--attended']), \
             patch('pathlib.Path',return_value=fake_path),patch('subprocess.run') as command:
            with self.assertRaisesRegex(RuntimeError,'STOP_AT_LOCAL_V380_GATE'):
                runpy.run_path(str(path),run_name='__main__')
        loader.assert_called_once();command.assert_not_called()
        monitor.find_pbam_com_port.assert_not_called();monitor.watch_boot.assert_not_called()


class V381CandidateTests(V380CandidateTests):
    folder_name = candidate._V381_FOLDER
    version_pins = candidate._V381
    audit_name = 'v381-final-candidate-audit-r3.json'
    extended_name = 'v381-extended-final-audit-r3.json'

    def extra_evidence(self):
        self.extended.update(
            boot_sha256=self.pins['boot'], kernel_sha256=self.pins['kernel'],
            watchdog_configuration_preserved=True, controlled_overlays_unchanged_from_v380=3,
            smem_reserved_page_proof_present=True, device_mapping_verified=False,
            gpu_execution=False,
            smem_core_symbols=[{'symbol':symbol,'bytes':value[0],'sha256':value[1]}
                               for symbol,value in candidate._V381_SMEM.items()])

    def load(self):
        return candidate.load_v381_audit(self.root,self.image)

    def test_gpu_semantics_and_smem_core_proof_rejected_even_with_changed_fixture_pins(self):
        original=copy.deepcopy(self.extended)
        for key,value in [('watchdog_configuration_preserved',False),
                          ('controlled_overlays_unchanged_from_v380',2),
                          ('smem_reserved_page_proof_present',False),
                          ('device_mapping_verified',True),('gpu_execution',True),
                          ('smem_core_symbols',[]),('kernel_sha256','bad')]:
            with self.subTest(key=key):
                self.extended=copy.deepcopy(original);self.extended[key]=value
                self.write_evidence()
                with patch.dict(self.version_pins,self.pins),self.assertRaises(candidate.CandidateError):
                    self.load()
        for mode in range(3):
            self.extended=copy.deepcopy(original)
            if mode==0:self.extended['smem_core_symbols'][0]['sha256']='bad'
            if mode==1:self.extended['smem_core_symbols'][0]['bytes']=4
            if mode==2:self.extended['smem_core_symbols'][0]['symbol']='_unrelated'
            self.write_evidence()
            with patch.dict(self.version_pins,self.pins),self.assertRaises(candidate.CandidateError):
                self.load()

class V381RunnerReachabilityTests(unittest.TestCase):
    def test_v381_gate_before_any_device_or_serial_operation(self):
        path=ROOT/'scripts/pbam00/single_boot_v369_win.py'
        monitor=Mock();loader=Mock(side_effect=RuntimeError('STOP_AT_LOCAL_V381_GATE'))
        fake_path=Mock();fake_path.name='sec-uefi-boot.img'
        fake_path.is_relative_to.return_value=True
        fake_path.__truediv__=Mock(return_value=fake_path)
        fake_path.resolve.return_value=fake_path
        fake_path.exists.return_value=False
        fake_path.with_suffix.return_value=fake_path
        with patch.dict(sys.modules,usb_serial_monitor_win=monitor,
                        gpu_firmware_upload=Mock(),gpu_boot_session=Mock(),
                        phone_candidate=Mock(load_v381_audit=loader)), \
             patch.object(sys,'argv',[str(path),'candidate/sec-uefi-boot.img','v381','--attended']), \
             patch('pathlib.Path',return_value=fake_path),patch('subprocess.run') as command:
            with self.assertRaisesRegex(RuntimeError,'STOP_AT_LOCAL_V381_GATE'):
                runpy.run_path(str(path),run_name='__main__')
        loader.assert_called_once();command.assert_not_called()
        monitor.find_pbam_com_port.assert_not_called()
        monitor.watch_boot.assert_not_called()


class PreviousBaselineGateTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.prev_dir = Path(self.temp.name) / 'v380'
        (self.prev_dir / 'pstore-after').mkdir(parents=True)
        payload = b'V380_SLOT0_ARCHIVED_CONTENT'
        self.slot0_sha = hashlib.sha256(payload).hexdigest()
        (self.prev_dir / 'pstore-after/dmesg-ramoops-0').write_bytes(payload)
        self.boot_id = 'ae9d2bd6-de05-4ad7-9fdc-f5554171cb7a'
        self.baseline = {
            'serial': 'b658f72c',
            'post_boot_id': self.boot_id,
            'pstore_after': {'dmesg-ramoops-0': self.slot0_sha},
        }

    def test_warm_recovery_requires_matching_live_pstore(self):
        res = candidate.verify_previous_baseline(
            self.prev_dir, self.baseline, self.boot_id,
            {'dmesg-ramoops-0': self.slot0_sha}, 'b658f72c')
        self.assertEqual(res['mode'], 'same_recovery_boot')
        with self.assertRaises(candidate.CandidateError):
            candidate.verify_previous_baseline(
                self.prev_dir, self.baseline, self.boot_id, {}, 'b658f72c')

    def test_cold_recovery_accepts_empty_volatile_pstore_only_when_archive_verified(self):
        new_boot = '6841c514-3ff2-42f3-a7ca-09783da0ad18'
        res = candidate.verify_previous_baseline(
            self.prev_dir, self.baseline, new_boot, {}, 'b658f72c')
        self.assertEqual(res['mode'], 'cold_recovery_after_verified_archive')
        self.assertTrue(res['previous_pstore_archive_verified'])
        # Refuse if changed boot_id carries an unreviewed live pstore entry.
        with self.assertRaises(candidate.CandidateError):
            candidate.verify_previous_baseline(
                self.prev_dir, self.baseline, new_boot,
                {'dmesg-ramoops-0': 'unexpected'}, 'b658f72c')
        # Refuse if host archive is missing or corrupted.
        (self.prev_dir / 'pstore-after/dmesg-ramoops-0').write_bytes(b'corrupt')
        with self.assertRaises(candidate.CandidateError):
            candidate.verify_previous_baseline(
                self.prev_dir, self.baseline, new_boot, {}, 'b658f72c')


if __name__=='__main__':unittest.main()
