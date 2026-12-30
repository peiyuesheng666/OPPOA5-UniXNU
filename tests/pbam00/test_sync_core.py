#!/usr/bin/env python3
"""Synthetic sparse-tree checks; no XNU build or device operations."""
import difflib
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('sync_core', ROOT / 'scripts/pbam00/sync_core.py')
core = importlib.util.module_from_spec(spec)
spec.loader.exec_module(core)


class CoreSyncTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='pbam-core-test-')
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.repo = self.root / 'repo'
        self.target = self.root / 'xnu'
        self.current = self.repo / 'patches/xnu/current'
        self.current.mkdir(parents=True)
        self.target.mkdir()
        self.paths = ['osfmk/ipc/mach_msg.c', 'bsd/kern/kern_exec.c']
        self.before = [b'old one\n', b'old two\n']
        self.after = [b'new one\n', b'new two\n']
        patch = ''
        files = []
        for name, old, new in zip(self.paths, self.before, self.after):
            dest = self.target / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(old)
            patch += ''.join(difflib.unified_diff(old.decode().splitlines(True),
                                                new.decode().splitlines(True),
                                                fromfile='a/' + name, tofile='b/' + name))
            files.append(dict(path=name, base_sha256=core.digest(old), current_sha256=core.digest(new)))
        (self.current / 'test.patch').write_text(patch)
        self.manifest = dict(format=1, patches=[dict(file='test.patch', sha256=core.digest(patch.encode()), files=files)])
        self.write_manifest()

    def write_manifest(self):
        (self.current / 'manifest.json').write_text(json.dumps(self.manifest))

    def plan(self):
        self.write_manifest()
        return core.plan_core_updates(self.target, self.repo)

    def test_base_plan_does_not_write(self):
        updates = self.plan()
        self.assertEqual([data for _, data in updates], self.after)
        self.assertEqual([(self.target / p).read_bytes() for p in self.paths], self.before)

    def test_current_is_idempotent(self):
        for path, data in self.plan():
            path.write_bytes(data)
        self.assertEqual(self.plan(), [])

    def test_missing_manifest_preserves_v369(self):
        (self.current / 'manifest.json').unlink()
        self.assertEqual(core.plan_core_updates(self.target, self.repo), [])

    def test_unknown_preimage_rejected(self):
        (self.target / self.paths[1]).write_text('local edit\n')
        with self.assertRaisesRegex(ValueError, 'preimage'):
            self.plan()
        self.assertEqual((self.target / self.paths[0]).read_bytes(), self.before[0])

    def test_partial_apply_rejected(self):
        (self.target / self.paths[0]).write_bytes(self.after[0])
        with self.assertRaisesRegex(ValueError, 'partially'):
            self.plan()

    def test_patch_hash_rejected(self):
        self.manifest['patches'][0]['sha256'] = '0' * 64
        with self.assertRaisesRegex(ValueError, 'hash mismatch'):
            self.plan()

    def test_postimage_hash_rejected(self):
        self.manifest['patches'][0]['files'][1]['current_sha256'] = '0' * 64
        with self.assertRaisesRegex(ValueError, 'postimage'):
            self.plan()

    def test_extra_patch_path_rejected(self):
        self.manifest['patches'][0]['files'].pop()
        with self.assertRaisesRegex(ValueError, 'paths differ'):
            self.plan()

    def test_duplicate_entry_rejected(self):
        self.manifest['patches'].append(self.manifest['patches'][0])
        with self.assertRaisesRegex(ValueError, 'Overlapping'):
            self.plan()

    def test_outside_core_rejected(self):
        self.manifest['patches'][0]['files'][0]['path'] = 'iokit/local.c'
        with self.assertRaisesRegex(ValueError, 'Not a core'):
            self.plan()

    def test_path_escape_rejected(self):
        for name in ('../escape', '/tmp/escape', 'osfmk/../../escape.c', 'osfmk//test.c', 'osfmk\\test.c'):
            with self.subTest(name=name), self.assertRaises(ValueError):
                core.safe_path(self.target, name)

    def test_symlink_target_rejected(self):
        dest = self.target / self.paths[0]
        dest.unlink()
        dest.symlink_to(self.target / self.paths[1])
        with self.assertRaisesRegex(ValueError, 'symbolic link'):
            self.plan()

    def test_symlink_manifest_rejected(self):
        manifest = self.current / 'manifest.json'
        outside = self.root / 'outside.json'
        manifest.rename(outside)
        manifest.symlink_to(outside)
        with self.assertRaisesRegex(ValueError, 'symbolic link'):
            core.plan_core_updates(self.target, self.repo)

    def test_symlink_root_rejected(self):
        alias = self.root / 'alias'
        alias.symlink_to(self.target, target_is_directory=True)
        with self.assertRaisesRegex(ValueError, 'symbolic links'):
            core.plan_core_updates(alias, self.repo)


if __name__ == '__main__':
    unittest.main()
