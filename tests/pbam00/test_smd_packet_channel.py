#!/usr/bin/env python3
"""Exercise the real SMD packet owner with fake I/O; never access a phone."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

class SmdPacketChannelTests(unittest.TestCase):
    def test_owner_under_sanitizers(self):
        with tempfile.TemporaryDirectory(prefix='pbam-smd-packet-', dir=os.environ.get('TMPDIR')) as tmp:
            exe = str(Path(tmp) / 'smd-packet')
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            '-g', '-fno-pie', '-no-pie',
                            str(ROOT / 'tests/pbam00/smd_packet_channel.cpp'), '-o', exe], check=True)
            subprocess.run([exe], check=True)

if __name__ == '__main__':
    unittest.main()
