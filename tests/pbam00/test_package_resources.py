"""Synthetic host-only resource propagation; no build, firmware or phone."""
import hashlib
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from scripts.pbam00 import package_resources as resources

class PackageResourcesTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR'))
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.fdt = self.root / resources._RESOURCE_FDT
        self.fdt.parent.mkdir(parents=True)
        self.fdt.write_bytes(b'SYNTHETIC_RESOURCE_NOT_REAL_FDT')
        self.pin = patch.object(resources, '_RESOURCE_SHA256',
                                hashlib.sha256(self.fdt.read_bytes()).hexdigest())
        self.pin.start()
        self.addCleanup(self.pin.stop)

    def prepare(self, env=None, tag='v381'):
        return resources.prepare_package_environment(self.root, env or {}, tag)

    def test_missing_environment_uses_pinned_archived_input_without_mutation(self):
        source = {'KEEP':'unchanged'}
        result = self.prepare(source)
        self.assertEqual(result['PBAM_PHONE_RESOURCE_FDT'], str(self.fdt))
        self.assertEqual(result['PBAM_VERSION_TAG'], 'v381')
        self.assertEqual(source, {'KEEP':'unchanged'})

    def test_explicit_relative_and_absolute_input_and_later_version(self):
        for path in [str(self.fdt),resources._RESOURCE_FDT]:
            result = self.prepare({'PBAM_PHONE_RESOURCE_FDT':path}, 'v382a')
            self.assertEqual(result['PBAM_PHONE_RESOURCE_FDT'],str(self.fdt))

    def test_missing_and_modified_input_rejected(self):
        self.fdt.write_bytes(b'MODIFIED')
        with self.assertRaises(ValueError):self.prepare()
        self.fdt.unlink()
        with self.assertRaises(FileNotFoundError):self.prepare()

    def test_outside_and_symlink_escape_rejected(self):
        with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as directory:
            outside=Path(directory)/'runtime.dtb';outside.write_bytes(self.fdt.read_bytes())
            with self.assertRaises(ValueError):self.prepare({'PBAM_PHONE_RESOURCE_FDT':str(outside)})
            self.fdt.unlink();self.fdt.symlink_to(outside)
            with self.assertRaises(ValueError):self.prepare()

    def test_legacy_v369_recovery_environment_unchanged_without_reading_input(self):
        self.fdt.unlink()
        env={'PBAM_PHONE_RESOURCE_FDT':'legacy-original','KEEP':'same'}
        self.assertEqual(self.prepare(env,'v369'),env)
        self.assertEqual(self.prepare({},'v380'),{})

    def test_invalid_version_rejected(self):
        for tag in ['','v381/other','381','v381aa']:
            with self.subTest(tag=tag),self.assertRaises(ValueError):self.prepare(tag=tag)

    def test_real_packaging_entry_propagates_environment(self):
        # Inspect the actual invocation, not a synthetic duplicate entry.
        import ast
        root=Path(__file__).resolve().parents[2]
        tree=ast.parse((root/'scripts/pbam00/sync_audit_package.py').read_text())
        calls=[n for n in ast.walk(tree) if isinstance(n,ast.Call) and
               isinstance(n.func,ast.Attribute) and n.func.attr=='run' and
               any(isinstance(a,ast.Constant) and a.value=='build_pkg_v10.sh'
                   for a in ast.walk(n))]
        # The path is constructed with SCRIPT_DIR / literal filename.
        self.assertEqual(len(calls),1)
        self.assertTrue(any(k.arg=='env' and isinstance(k.value,ast.Name) and
                            k.value.id=='package_environment' for k in calls[0].keywords))

if __name__=='__main__':unittest.main()
