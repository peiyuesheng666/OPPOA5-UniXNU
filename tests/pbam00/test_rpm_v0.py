#!/usr/bin/env python3
"""Run the production RPM v0 codec/exchange under host ASan/UBSan; no hardware."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

class RpmV0Tests(unittest.TestCase):
    def test_production_codec_and_exchange(self):
        with tempfile.TemporaryDirectory(prefix='pbam-rpm-v0-', dir=os.environ.get('TMPDIR')) as tmp:
            exe = str(Path(tmp)/'rpm-v0')
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            '-g', '-no-pie', str(ROOT/'tests/pbam00/rpm_v0.cpp'), '-o', exe], check=True)
            subprocess.run([exe], check=True)

if __name__ == '__main__':
    unittest.main()
