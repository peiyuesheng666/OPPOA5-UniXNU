#!/usr/bin/env python3
"""Exercise production read-only SMD discovery with synthetic IOKit metadata."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]
class SmdDiscoveryXnuTests(unittest.TestCase):
    def test_metadata_discovery_and_mapping_faults(self):
        with tempfile.TemporaryDirectory(prefix='pbam-smd-discovery-', dir=os.environ.get('TMPDIR')) as tmp:
            exe = str(Path(tmp)/'smd-discovery')
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            '-g', '-no-pie', '-I'+str(ROOT/'tests/pbam00/fakes/smem_xnu'),
                            str(ROOT/'tests/pbam00/smd_discovery_xnu.cpp'), '-o', exe], check=True)
            subprocess.run([exe], check=True)
if __name__ == '__main__':
    unittest.main()
