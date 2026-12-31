#!/usr/bin/env python3
"""Production XNU factory with fake IOKit/authority, not a phone mapping."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]
class SmdMappedXnuTests(unittest.TestCase):
    def test_mapping_geometry_permit_cache_and_lifetime(self):
        with tempfile.TemporaryDirectory(prefix='pbam-smd-map-', dir=os.environ.get('TMPDIR')) as tmp:
            exe = str(Path(tmp) / 'smd-mapped-xnu')
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            '-g', '-fno-pie', '-no-pie',
                            '-I'+str(ROOT/'tests/pbam00/fakes/smd_mapping'),
                            str(ROOT/'tests/pbam00/smd_mapped_xnu.cpp'), '-o', exe], check=True)
            subprocess.run([exe], check=True)
if __name__ == '__main__': unittest.main()
