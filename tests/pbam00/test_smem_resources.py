#!/usr/bin/env python3
"""Preserve the complete ADT and exercise its production runtime resource gate."""
import hashlib
import importlib.util
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('smem_adt', ROOT/'scripts/pbam00/patch_smem_adt.py')
adt = importlib.util.module_from_spec(spec)
spec.loader.exec_module(adt)


def baseline():
    # Synthetic complete tree with identity, gestures, eight CPU declarations,
    # and opaque wide data, independent of any private local candidate.
    return adt._node('device-tree', {'compatible': b'qcom,sdm450\0',
                     'model': b'iPhone10,6\0', 'target-type': b'D221\0',
                     'reg': bytes(range(32))}, [
        adt._node('chosen', {'darwin-board': b'pbam00\0', 'opaque': b'\x81\0\xff'}),
        adt._node('buttons', {'home-button-type': struct.pack('<I', 2)}),
        adt._node('cpus', {}, [adt._node(f'cpu{i}', {'reg': struct.pack('<I', i)}) for i in range(8)])])


DTS = '''/dts-v1/;
/ { qcom,msm-id = <338 0>; qcom,board-id = <11 1 18031>;
 soc {
  qcom,smem@86300000 { compatible = "qcom,smem";
   reg = <0x86300000 0x100000 0xb011008 4 0x60000 0x8000 0x193d000 8>;
   reg-names = "smem", "irq-reg-base", "aux-mem1", "smem_targ_info_reg";
   qcom,smd-rpm { compatible = "qcom,smd"; qcom,smd-edge = <15>;
    qcom,smd-irq-offset = <0>; qcom,smd-irq-bitmask = <1>;
    interrupts = <0 168 1>; }; };
  qcom,rpm-smd { compatible = "qcom,rpm-smd";
   rpm-channel-name = "rpm_requests"; rpm-channel-type = <15>; };
  qcom,ipc-spinlock@1905000 { compatible = "qcom,ipc-spinlock-sfpb";
   reg = <0x1905000 0x8000>; qcom,num-locks = <8>; };
 }; };
'''


class SmemResourcesTests(unittest.TestCase):
    def test_append_preserves_every_existing_byte_except_root_child_count(self):
        base = baseline()
        result = adt.patch(base, bytes(range(32)))
        self.assertNotIn('/pbam00-resources/smd-rpm', adt.parse(result))
        rpm = adt.patch(base, bytes(range(32)), rpm=True)
        self.assertEqual(adt.parse(rpm)['/pbam00-resources/smd-rpm']['notify-register'], struct.pack('<QQ', 0xb011008, 4))
        self.assertEqual(base[:4], result[:4])
        self.assertEqual(base[8:], result[8:len(base)])
        self.assertEqual(struct.unpack_from('<I', result, 4)[0], 4)
        old, new = adt.parse(base), adt.parse(result)
        for path, props in old.items():
            self.assertEqual(props, new[path])
        self.assertEqual(new['/pbam00-resources']['source-fdt-sha256'], bytes(range(32)))
        self.assertEqual(new['/pbam00-resources/smem']['primary'], struct.pack('<QQ', 0x86300000, 0x100000))
        for malformed in (base[:-1], base+b'\0', b'\0'*8, base[:4]+b'\xff'*4+base[8:]):
            with self.assertRaises(ValueError):
                adt.patch(malformed, bytes(32))
        with self.assertRaises(ValueError):
            adt.patch(result, bytes(32))
        with self.assertRaises(ValueError):
            adt.patch(base.replace(b'D221\0', b'D222\0'), bytes(32))
        with self.assertRaises(ValueError):
            adt.patch(base, bytes(31))

    def test_parser_rejects_duplicate_properties_and_siblings(self):
        base = baseline()
        # Rewrite same-length target-type into compatible to create a duplicate.
        duplicate = base.replace(b'target-type'+bytes(21), b'compatible'+bytes(22), 1)
        with self.assertRaises(ValueError):
            adt.parse(duplicate)
        duplicate = adt._node('root', {}, [adt._node('x', {}), adt._node('x', {})])
        with self.assertRaises(ValueError):
            adt.parse(duplicate)

    def test_source_resource_mismatches_and_missing_properties(self):
        observed = {}
        def collect(path, key, kind):
            # Capture expected query set from an independent compiled FDT below.
            return observed[(path, key, kind)]
        with tempfile.TemporaryDirectory(prefix='smem-dt-', dir=os.environ.get('TMPDIR')) as t:
            t = Path(t); (t/'input.dts').write_text(DTS)
            subprocess.run(['dtc', '-q', '-I', 'dts', '-O', 'dtb', '-o', str(t/'input.dtb'), str(t/'input.dts')], check=True)
            def get(path, key, kind):
                v = subprocess.check_output(['fdtget', '-d', '', '-t'+kind, str(t/'input.dtb'), path, key], text=True).split()
                value = v if kind == 's' else [int(x, 16) for x in v]
                observed[(path, key, kind)] = value
                return value
            adt.resource_properties(get, rpm=True)
        for bad in observed:
            def changed(path, key, kind):
                v = collect(path, key, kind)
                return (['disabled'] if key == 'status' else v[:-1]) if (path, key, kind) == bad else v
            with self.assertRaises(ValueError):
                adt.resource_properties(changed, rpm=True)

    def test_cli_and_runtime_gate_interoperate(self):
        with tempfile.TemporaryDirectory(prefix='smem-adt-', dir=os.environ.get('TMPDIR')) as t:
            t = Path(t); (t/'base.adt').write_bytes(baseline()); (t/'input.dts').write_text(DTS)
            subprocess.run(['dtc', '-q', '-I', 'dts', '-O', 'dtb', '-o', str(t/'input.dtb'), str(t/'input.dts')], check=True)
            args = ['python3', str(ROOT/'scripts/pbam00/patch_smem_adt.py'), str(t/'base.adt'), str(t/'input.dtb'), str(t/'output.adt'), '--rpm']
            subprocess.run(args, check=True)
            output = (t/'output.adt').read_bytes()
            self.assertEqual(adt.parse(output)['/pbam00-resources']['source-fdt-sha256'], hashlib.sha256((t/'input.dtb').read_bytes()).digest())
            failed = subprocess.run(args, capture_output=True)
            self.assertNotEqual(failed.returncode, 0)
            self.assertEqual((t/'output.adt').read_bytes(), output)
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-g', '-no-pie',
                            str(ROOT/'tests/pbam00/smem_resources.cpp'), '-o', str(t/'gate')], check=True)
            subprocess.run([str(t/'gate'), str(t/'output.adt')], check=True)


if __name__ == '__main__':
    unittest.main()
