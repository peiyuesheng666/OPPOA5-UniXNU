#!/usr/bin/env python3
"""Exercise the production allocator console with real resource/header decoders.

SecureDT, heap and capture are host mocks. This does not access SMEM or model
SFPB arbitration; actual mapping/lock semantics have separate adapter tests.
"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class SmemConsoleTests(unittest.TestCase):
    def test_production_command_lifetime_and_diagnostics(self):
        source = (ROOT/'drivers/pbam00/iokit/Kernel/PbamUsbSerial.cpp').read_text()
        begin = source.index('// --- Explicit allocator-header diagnostic')
        end = source.index('// Read the GCC graphics page only.', begin)
        template = (ROOT/'tests/pbam00/smem_console.cpp').read_text()
        self.assertEqual(template.count('// PRODUCTION_CONSOLE'), 1)
        code = template.replace('// PRODUCTION_CONSOLE', source[begin:end])
        cases = ['missing', 'wrong', 'lookup_error', 'null_entry', 'property_error',
                 'null_property', 'heap_retry', 'lock_retry', 'map_failure',
                 'success', 'missing_items', 'resource_removed']
        cases += ['smd_missing', 'smd_heap', 'smd_lock', 'smd_map', 'smd_shared']
        cases += ['smd_result_' + str(i) for i in range(1, 9)]
        cases += ['capture_' + str(i) for i in range(1, 7)]
        cases += ['map_stage_' + str(i) for i in range(12)]
        cases += ['smd_stage_' + str(i) for i in range(12)]
        with tempfile.TemporaryDirectory(prefix='pbam-smem-console-',
                                         dir=os.environ.get('TMPDIR')) as tmp:
            cpp = Path(tmp)/'console.cpp'
            exe = Path(tmp)/'console'
            cpp.write_text(code)
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            '-g', '-no-pie', '-I'+str(ROOT/'drivers/pbam00/iokit/Kernel'),
                            str(cpp), '-o', str(exe)], check=True)
            for case in cases:
                with self.subTest(case=case):
                    subprocess.run([str(exe), case], check=True)
        self.assertIn('nt == 2 && str_eq(tok[1], "smem")', source)
        self.assertIn('gpu smem', source)
        self.assertIn('nt == 2 && str_eq(tok[1], "smd")', source)
        self.assertIn('gpu smd', source)
        print(f'PASS {len(cases)} production SMEM console host scenarios: '
              'resource rejection, heap/lock retry, sticky mapping failure, '
              'capture errors, all create-failure stage/geometry messages, preserved first failure, '
              'no device I/O or remote-lock arbitration')


if __name__ == '__main__':
    unittest.main()
