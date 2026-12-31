#!/usr/bin/env python3
"""Test exact-width SMD accesses using host memory, never a physical mapping."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

class SmdMappedIoTests(unittest.TestCase):
    def test_mapped_io_under_sanitizers(self):
        with tempfile.TemporaryDirectory(prefix='pbam-smd-mapped-', dir=os.environ.get('TMPDIR')) as tmp:
            exe = str(Path(tmp) / 'smd-mapped')
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            '-g', '-fno-pie', '-no-pie',
                            str(ROOT / 'tests/pbam00/smd_mapped_io.cpp'), '-o', exe], check=True)
            subprocess.run([exe], check=True)

if __name__ == '__main__':
    unittest.main()
