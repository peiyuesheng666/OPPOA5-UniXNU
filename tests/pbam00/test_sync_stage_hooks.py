#!/usr/bin/env python3
"""Synthetic host-only regression for exact enabled SList synchronization."""
import importlib.util
from pathlib import Path
import struct
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('sync_stage_hooks', ROOT / 'scripts/pbam00/sync_stage_hooks.py')
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
sync = module.synchronize_enabled_hooks


class HookSyncTests(unittest.TestCase):
    def setUp(self):
        self.source = ('prefix\n{ 41u, 0x2611c8u, 0xd10083ffu, 0x40e410u, 0u, StubP, 40u },\n'
                       '{  0u, 0x3fbc00u, 0xd10603ffu, 0x40e510u, 0u, StubE, 106u },\n'
                       + '{ 0u, 0u, 0u, 0u, 0u, NULL, 0u },\n' * 4 + 'suffix\n')
        self.kernel = bytearray(0x1000)
        self.targets = {'_panic': 0x100, '_panic_with_thread_kernel_state': 0x200}
        self.insns = {'_panic': 0xd10083ff, '_panic_with_thread_kernel_state': 0xd10643ff}
        self.offsets = {'StubP': 0x500, 'StubE': 0x600}
        self.counts = {'StubP': 3, 'StubE': 4}
        for name, target in self.targets.items():
            struct.pack_into('<I', self.kernel, target, self.insns[name])

    def run_sync(self):
        return sync(self.source, bytes(self.kernel), self.targets, self.insns, self.offsets, self.counts)

    def test_all_fields_and_exception_instruction_updated(self):
        result, audit = self.run_sync()
        self.assertIn('{ 41u, 0x100u, 0xd10083ffu, 0x500u, 0u, StubP, 3u }', result)
        self.assertIn('{  0u, 0x200u, 0xd10643ffu, 0x600u, 0u, StubE, 4u }', result)
        self.assertEqual(len(audit), 2)
        self.assertTrue(all(row['kernel_instruction_verified'] for row in audit))
        self.assertEqual(audit[1]['previous_expected_instruction'], '0xd10603ff')

    def test_disabled_rows_and_unrelated_source_unchanged(self):
        result, _ = self.run_sync()
        self.assertEqual(result.count('NULL, 0u }'), 4)
        self.assertEqual(result.splitlines()[3:], self.source.splitlines()[3:])
        self.assertTrue(result.startswith('prefix\n'))

    def test_idempotent(self):
        first, _ = self.run_sync()
        self.source = first
        second, _ = self.run_sync()
        self.assertEqual(first, second)

    def test_actual_v380_regression_offsets(self):
        self.kernel = bytearray(0x420000)
        self.targets = {'_panic': 0x26d398, '_panic_with_thread_kernel_state': 0x40bd20}
        self.offsets = {'StubP': 0x409390, 'StubE': 0x409490}
        self.counts = {'StubP': 40, 'StubE': 106}
        for name, target in self.targets.items():
            struct.pack_into('<I', self.kernel, target, self.insns[name])
        result, _ = self.run_sync()
        self.assertIn('0x26d398u, 0xd10083ffu, 0x409390u', result)
        self.assertIn('0x40bd20u, 0xd10643ffu, 0x409490u', result)

    def test_missing_row_rejected(self):
        self.source = self.source.replace('StubP', 'Missing')
        with self.assertRaisesRegex(ValueError, 'exactly one'): self.run_sync()

    def test_duplicate_row_rejected(self):
        self.source += self.source.splitlines()[1]
        with self.assertRaisesRegex(ValueError, 'exactly one'): self.run_sync()

    def test_call_row_not_silently_enabled(self):
        self.source = self.source.replace('0u, StubP', '1u, StubP')
        with self.assertRaises(ValueError): self.run_sync()

    def test_extra_target_rejected(self):
        self.targets['_bsd_init'] = 0x300
        with self.assertRaises(ValueError): self.run_sync()

    def test_missing_instruction_rejected(self):
        del self.insns['_panic']
        with self.assertRaises(ValueError): self.run_sync()

    def test_extra_stub_rejected(self):
        self.offsets['Stub0'] = 0x700
        with self.assertRaises(ValueError): self.run_sync()

    def test_target_bounds_and_alignment_rejected(self):
        for value in (-4, 0x1001, 0x101, 0x100000000):
            with self.subTest(value=value):
                self.targets['_panic'] = value
                with self.assertRaises(ValueError): self.run_sync()

    def test_boolean_metadata_rejected(self):
        self.targets['_panic'] = True
        with self.assertRaises(ValueError): self.run_sync()

    def test_kernel_instruction_mismatch_rejected(self):
        self.insns['_panic'] ^= 4
        with self.assertRaisesRegex(ValueError, 'instruction differs'): self.run_sync()

    def test_zero_instruction_rejected(self):
        self.insns['_panic'] = 0
        with self.assertRaises(ValueError): self.run_sync()

    def test_stub_count_and_alignment_rejected(self):
        for value in (0, -1, 1025):
            with self.subTest(value=value):
                self.counts['StubP'] = value
                with self.assertRaises(ValueError): self.run_sync()
        self.counts['StubP'] = 3
        self.offsets['StubP'] = 0x501
        with self.assertRaises(ValueError): self.run_sync()

    def test_nonzero_stub_rejected(self):
        self.kernel[0x500] = 1
        with self.assertRaisesRegex(ValueError, 'must be empty'): self.run_sync()

    def test_overlapping_stubs_rejected(self):
        self.offsets['StubE'] = 0x504
        with self.assertRaisesRegex(ValueError, 'overlap'): self.run_sync()

    def test_duplicate_hook_targets_rejected(self):
        self.targets['_panic_with_thread_kernel_state'] = 0x100
        self.insns['_panic_with_thread_kernel_state'] = self.insns['_panic']
        with self.assertRaisesRegex(ValueError, 'overlap'): self.run_sync()

    def test_source_and_kernel_types_rejected(self):
        with self.assertRaises(ValueError): sync(None, bytes(self.kernel), self.targets, self.insns, self.offsets, self.counts)
        with self.assertRaises(ValueError): sync(self.source, self.kernel, self.targets, self.insns, self.offsets, self.counts)

    def test_public_pipeline_checks_symbol_identity_before_write(self):
        source = (ROOT / 'scripts/pbam00/sync_audit_package.py').read_text()
        self.assertIn('from sync_stage_hooks import synchronize_enabled_hooks', source)
        check = source.index('assert va_to_file(syms[hook["symbol"]])')
        self.assertLess(check, source.index('f.write_text(s)'))
        self.assertIn('"enabled_hooks": enabled_hooks', source)


if __name__ == '__main__':
    unittest.main(verbosity=2)
