#!/usr/bin/env python3
"""Actual packet/exchange service with synthetic remote I/O, never a phone."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class RpmChannelTests(unittest.TestCase):
    def test_single_owner_packet_exchange_integration(self):
        with tempfile.TemporaryDirectory(prefix='pbam-rpm-channel-',
                                         dir=os.environ.get('TMPDIR')) as tmp:
            exe = str(Path(tmp) / 'rpm-channel')
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            '-g', '-no-pie', str(ROOT / 'tests/pbam00/rpm_channel.cpp'),
                            '-o', exe], check=True)
            subprocess.run([exe], check=True)


if __name__ == '__main__':
    unittest.main()
