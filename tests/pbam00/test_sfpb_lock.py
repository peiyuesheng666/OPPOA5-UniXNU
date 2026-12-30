#!/usr/bin/env python3
"""Run the production SFPB ownership primitive under host ASan/UBSan; no hardware."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

class SfpbLockTests(unittest.TestCase):
    def test_production_lock_ownership(self):
        with tempfile.TemporaryDirectory(prefix='pbam-sfpb-', dir=os.environ.get('TMPDIR')) as tmp:
            exe = str(Path(tmp)/'sfpb-lock')
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            '-g', '-no-pie', str(ROOT/'tests/pbam00/sfpb_lock.cpp'), '-o', exe], check=True)
            subprocess.run([exe], check=True)

if __name__ == '__main__':
    unittest.main()
