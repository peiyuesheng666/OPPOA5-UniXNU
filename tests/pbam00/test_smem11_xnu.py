#!/usr/bin/env python3
"""Exercise production XNU SMEM mapping/lifetime paths with fault-injected IOKit."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]
class Smem11XnuTests(unittest.TestCase):
    def test_mapping_and_capture_lifetime(self):
        with tempfile.TemporaryDirectory(prefix='pbam-smem11-xnu-', dir=os.environ.get('TMPDIR')) as tmp:
            exe = str(Path(tmp)/'smem11-xnu')
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            '-g', '-no-pie', '-I'+str(ROOT/'tests/pbam00/fakes/smem_xnu'),
                            str(ROOT/'tests/pbam00/smem11_xnu.cpp'), '-o', exe], check=True)
            subprocess.run([exe], check=True)
if __name__ == '__main__':
    unittest.main()
