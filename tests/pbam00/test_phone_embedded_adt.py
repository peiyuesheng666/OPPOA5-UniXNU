"""Regression for the actual embedded ADT, which replaces the FAT copy."""
import hashlib
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'UniXNU-pbam00/scripts'))
import stage_phone_stream_loader as loader
sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_smem_resources import adt, DTS

# A synthetic PBAM00-shaped FDT, with no original device identifiers or data.
FULL_DTS = DTS.replace(
    '/ { qcom,msm-id',
    '/ { #address-cells = <2>; #size-cells = <2>; qcom,msm-id').replace(
    ' soc {',
    ''' memory { device_type = "memory"; reg = <0 0x80000000 0 0x40000000>; };
    cpus { cpu@0 { reg = <0>; }; };
    psci { compatible = "arm,psci-1.0"; method = "smc"; };
    soc {
    interrupt-controller@b000000 { compatible = "qcom,msm-qgic2";
      reg = <0xb000000 0x1000 0xb002000 0x1000>; };
    timer { compatible = "arm,armv8-timer"; clock-frequency = <19200000>;
      interrupts = <1 2 0xff08 1 3 0xff08 1 4 0xff08 1 1 0xff08>; };
    timer@b120000 { compatible = "arm,armv7-timer-mem";
      reg = <0xb120000 0x1000>; clock-frequency = <19200000>; };''')


def embedded(header):
    return bytes(int(x, 16) for x in re.findall(r'0x([0-9a-f]{2})', header.read_text()))


class EmbeddedAdtTests(unittest.TestCase):
    def test_final_header_preserves_boot_tree_and_declares_validated_resources(self):
        with tempfile.TemporaryDirectory(prefix='phone-embedded-adt-', dir=os.environ.get('TMPDIR')) as tmp:
            tmp = Path(tmp)
            for name in ('UniXNU-pbam00/dts/xnu8792/build_adt.py',
                         'scripts/pbam00/patch_smem_adt.py'):
                dest = tmp / name
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.symlink_to(ROOT / name)
            fdt = tmp / 'UniXNU-pbam00/reports/evidence/a5-live-fdt.dtb'
            fdt.parent.mkdir(parents=True)
            dts = tmp / 'source.dts'
            dts.write_text(FULL_DTS)
            subprocess.run(['dtc', '-q', '-I', 'dts', '-O', 'dtb', '-o', str(fdt), str(dts)], check=True)
            with patch.object(loader, 'ROOT', tmp), patch.object(loader.os, 'urandom', return_value=bytes(256)):
                old, new = tmp/'base.h', tmp/'resources.h'
                loader.build_phone_xnu_adt_header(old)
                loader.build_phone_xnu_adt_header(new, resource_fdt=fdt)
                before, after = embedded(old), embedded(new)
                self.assertEqual(before[:4], after[:4])
                self.assertEqual(before[8:], after[8:len(before)])
                self.assertEqual(struct.unpack_from('<I', after, 4)[0], struct.unpack_from('<I', before, 4)[0] + 1)
                original, result = adt.parse(before), adt.parse(after)
                for path, props in original.items():
                    self.assertEqual(result[path], props)
                self.assertEqual(result['/']['model'], b'iPhone10,6\0')
                self.assertEqual(result['/buttons']['home-button-type'], struct.pack('<I', 2))
                self.assertEqual(result['/chosen']['random-seed'], bytes(256))
                self.assertEqual(result['/pbam00-resources']['source-fdt-sha256'], hashlib.sha256(fdt.read_bytes()).digest())
                self.assertEqual(result['/pbam00-resources/smem']['primary'], struct.pack('<QQ', 0x86300000, 0x100000))
                self.assertNotIn('/pbam00-resources/smd-rpm', result)
                # The exact FDT supplied for resources must pass the board gate.
                bad = tmp/'wrong.dtb'
                dts.write_text(FULL_DTS.replace('qcom,msm-id = <338 0>', 'qcom,msm-id = <339 0>'))
                subprocess.run(['dtc', '-q', '-I', 'dts', '-O', 'dtb', '-o', str(bad), str(dts)], check=True)
                with self.assertRaises(ValueError):
                    loader.build_phone_xnu_adt_header(tmp/'rejected.h', resource_fdt=bad)
                self.assertFalse((tmp/'rejected.h').exists())
                with self.assertRaises(FileNotFoundError):
                    loader.build_phone_xnu_adt_header(tmp/'missing.h', resource_fdt=tmp/'absent.dtb')
                self.assertFalse((tmp/'missing.h').exists())


if __name__ == '__main__':
    unittest.main()
