#!/usr/bin/env python3
"""Run the production SMEM11 metadata resolver under host ASan/UBSan; no hardware."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

class Smem11Tests(unittest.TestCase):
    def test_production_snapshot_resolver(self):
        with tempfile.TemporaryDirectory(prefix='pbam-smem11-', dir=os.environ.get('TMPDIR')) as tmp:
            exe = str(Path(tmp)/'smem11')
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            '-g', '-no-pie', str(ROOT/'tests/pbam00/smem11.cpp'), '-o', exe], check=True)
            subprocess.run([exe], check=True)

if __name__ == '__main__':
    unittest.main()
