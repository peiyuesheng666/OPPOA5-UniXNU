#!/usr/bin/env python3
"""Exact hash-pinned production io_map patch with host allocation stubs."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
PATCH = ROOT / 'patches/xnu/current/0003-apcs-shared-device-map.patch'

def sources():
    manifest = json.loads((PATCH.parent / 'manifest.json').read_text())
    entry = next(e for e in manifest['patches'] if e['file'] == PATCH.name)
    raw = PATCH.read_bytes()
    if hashlib.sha256(raw).hexdigest() != entry['sha256']:
        raise ValueError('APCC patch digest differs from manifest')
    lines = raw.decode().splitlines(True)
    if sum(line.startswith('@@ ') for line in lines) != 1:
        raise ValueError('APCC fixture requires one whole-file context hunk')
    before, after = [], []
    for line in lines:
        if line.startswith(('--- ', '+++ ', '@@ ')):
            continue
        if line.startswith((' ', '-')):
            before.append(line[1:])
        if line.startswith((' ', '+')):
            after.append(line[1:])
    before, after = ''.join(before), ''.join(after)
    item = entry['files'][0]
    if hashlib.sha256(before.encode()).hexdigest() != item['base_sha256']:
        raise ValueError('APCC fixture does not cover the full preimage')
    if hashlib.sha256(after.encode()).hexdigest() != item['current_sha256']:
        raise ValueError('APCC fixture does not cover the full postimage')
    return before, after

def compile_run(source, directory, baseline=False, nonboard=False):
    directory = Path(directory)
    begin = source.index('/* PBAM00 shared APCC mapping:') if not baseline else source.index("vm_offset_t" + chr(10) + "io_map(")
    # Everything through EOF is the exact production helper/function C, no
    # replacement of C branches, atomics or arithmetic by the host harness.
    (directory / 'production-apcs-map.inc').write_text(source[begin:])
    executable = directory / 'apcs-shared'
    argv = ['gcc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
            '-Wno-misleading-indentation', '-Wno-unused-function', '-g', '-fsanitize=address,undefined',
            '-fno-omit-frame-pointer', '-fno-pie', '-no-pie', '-pthread',
            '-I'+str(directory), str(ROOT/'tests/pbam00/apcs_shared_io_map.c'),
            '-o', str(executable)]
    if baseline:
        argv.insert(1, '-DPBAM_APCS_BASELINE')
    if nonboard:
        argv.insert(1, '-DPBAM_APCS_NONBOARD')
    subprocess.run(argv, check=True)
    subprocess.run([str(executable)], check=True)

class ApcsSharedMapTests(unittest.TestCase):
    def test_single_mapping_cache_pages_and_permanent_lifetime(self):
        with tempfile.TemporaryDirectory(prefix='pbam-apcs-map-', dir=os.environ.get('TMPDIR')) as temporary:
            _, current = sources()
            compile_run(current, temporary)

    def test_other_boards_preserve_original_io_mapping(self):
        with tempfile.TemporaryDirectory(prefix='pbam-apcs-nonboard-', dir=os.environ.get('TMPDIR')) as temporary:
            _, current = sources()
            compile_run(current, temporary, nonboard=True)

if __name__ == '__main__':
    unittest.main()
