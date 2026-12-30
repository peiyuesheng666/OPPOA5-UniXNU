#!/usr/bin/env python3
"""Run the production S2 vote reducer under host ASan/UBSan; no hardware."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

class RpmS2VotesTests(unittest.TestCase):
    def test_production_vote_reducer(self):
        with tempfile.TemporaryDirectory(prefix='pbam-rpm-s2-', dir=os.environ.get('TMPDIR')) as tmp:
            exe = str(Path(tmp)/'rpm-s2-votes')
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            '-g', '-no-pie', str(ROOT/'tests/pbam00/rpm_s2_votes.cpp'), '-o', exe], check=True)
            subprocess.run([exe], check=True)

if __name__ == '__main__':
    unittest.main()
