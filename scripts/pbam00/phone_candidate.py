"""Local final-candidate evidence gates; no device commands or image rebuilding."""
import hashlib
import json
from pathlib import Path

_V380_FOLDER = 'out/test-logs/v380-hook-correction-20261230T234611Z'
_V380 = {
    'boot': '931e783d6fed6ac15c8eb05a19f49182c491ab8c1674b38de372b3f217b0c4a0',
    'kernel': 'a193da5d9a96c1ac7c851a81852100b2b485a057c2d4c1347096d19e3191a98c',
    'audit': '5ee65f512ac5be0151e5a3b451a27c92c76a5791211298523bb2b4609820b286',
    'extended': 'cc291797da76c1446e20160ab7803faf3afcc4997fbfba3cc91cb76b511900f3',
}

_V381_FOLDER = 'out/test-logs/gpu-smem-carveout-20261231'
_V381 = {
    'boot': '74df58adc02cff06247f438b8fd6d38e802ca3f160913ef7214eeaeee598e80a',
    'kernel': '8f86a21860977378467b3bb4600bfb80bbb8f840d6e18db003da1c264350df5b',
    'audit': 'c43431c2729fca39c0f0676eb820646d81cea6da0b835647ce3582eced176570',
    'extended': '2535c71e18caa2703d2436daded6816d3ad1b6aa4a7ce725e8b257a1de20857a',
}
_V381_SMEM = {
    '_pbam_smem_reserved_pages': (64, '1f644f2792dd93218ce2c51e1e6b44fa4f9627ae3cd37902d15bd70ca2c226f3'),
    '_pbam_smem_carveout_active': (4, 'df3f619804a92fdb4057192dc43dd748ea778adc52bc498ce80524c014b81119'),
}


class CandidateError(ValueError):
    pass


def _need(condition, message):
    if not condition:
        raise CandidateError(message)


def _inside(root, path):
    resolved = path.resolve()
    _need(resolved.is_relative_to(root / 'out/test-logs'), 'Evidence outside project test logs')
    return resolved


def _pinned_json(root, path, digest):
    path = _inside(root, path)
    data = path.read_bytes()
    _need(hashlib.sha256(data).hexdigest() == digest, 'Candidate audit bytes changed: ' + path.name)
    value = json.loads(data)
    _need(isinstance(value, dict), 'Audit must be an object')
    return value


def _load_final_audit(root, image, *, pins, folder_name, audit_name, extended_name):
    """Accept only the already-audited corrected v380, never its failed old image.

    This is a LOCAL gate. It grants no attendance, target identity, pstore,
    watchdog or COM ownership; the runner must independently enforce those.
    It neither re-extracts/rebuilds an image nor reads any device partition.
    """
    root = Path(root).resolve()
    image = _inside(root, Path(image))
    _need(image.name == 'sec-uefi-boot.img', 'Unexpected candidate filename')
    # Stream the host file, without keeping a boot image in temporary RAM.
    digest = hashlib.sha256()
    with image.open('rb') as source:
        for block in iter(lambda: source.read(1024 * 1024), b''):
            digest.update(block)
    _need(digest.hexdigest() == pins['boot'], 'Not the pinned corrected audited image')
    folder = root / folder_name
    audit = _pinned_json(root, folder / audit_name, pins['audit'])
    extended = _pinned_json(root, folder / extended_name, pins['extended'])
    _need(audit.get('passed') is True and audit.get('boot_sha256') == pins['boot'] and
          audit.get('kernel_sha256') == pins['kernel'] and
          audit.get('resident_spans_verified') == 65 and audit.get('work_fstype') == 'ext4',
          'Final byte/layout audit failed')
    flags = audit.get('flags', {})
    for key, expected in [('_pbam_irq_diag_enabled', 0), ('_pbam_exec_diag_enabled', 0),
                          ('_pbam_compact_diag_enabled', 1)]:
        _need(isinstance(flags.get(key), dict) and flags[key].get('value') == expected,
              'Unexpected diagnostic flag: ' + key)
    adt = extended.get('embedded_adt', {})
    _need(extended.get('status') == 'PASS' and extended.get('flashed') is False and
          extended.get('cpu_roots_machine_code_preserved') is True and
          extended.get('iphone_x_gesture_and_smem_properties') == 'PASS' and
          extended.get('ipc_markers_in_final_kernel') == 'PASS' and
          extended.get('protected_source_hashes_verified') == 266 and
          isinstance(adt, dict) and adt.get('passed') is True and
          adt.get('boot_sha256') == pins['boot'] and adt.get('phone_tested') is False,
          'Extended final hooks/ADT/IPC audit failed')
    hooks = extended.get('hooks', [])
    _need(isinstance(hooks, list) and len(hooks) == 2 and
          {h.get('symbol') for h in hooks if isinstance(h, dict)} ==
          {'_panic', '_panic_with_thread_kernel_state'} and
          all(isinstance(h, dict) and all(h.get(k) is True for k in
              ('kernel_instruction_verified', 'symbol_target_verified',
               'compiled_count_verified')) and h.get('compiled_row_prefix_count') == 1 and
              h.get('compiled_stub_count') == 1 for h in hooks),
          'Compiled enabled-hook audit failed')
    return audit, str((folder / audit_name).relative_to(root)), \
        str((folder / extended_name).relative_to(root))


def load_v380_audit(root, image):
    return _load_final_audit(root, image, pins=_V380, folder_name=_V380_FOLDER,
                            audit_name='v380-final-candidate-audit.json',
                            extended_name='extended-final-audit-r2.json')


def load_v381_audit(root, image):
    """Accept only corrected v381; reject the packaged candidate missing SMEM ADT.

    No attendance, physical mapping/RPM authority or GPU execution is granted.
    The byte audit pins contain no device commands and never rebuild an image.
    """
    result = _load_final_audit(root, image, pins=_V381, folder_name=_V381_FOLDER,
                              audit_name='v381-final-candidate-audit-r3.json',
                              extended_name='v381-extended-final-audit-r3.json')
    extended = _pinned_json(Path(root).resolve(), Path(root).resolve() / result[2],
                            _V381['extended'])
    _need(extended.get('boot_sha256') == _V381['boot'] and
          extended.get('kernel_sha256') == _V381['kernel'] and
          extended.get('watchdog_configuration_preserved') is True and
          extended.get('controlled_overlays_unchanged_from_v380') == 3 and
          extended.get('smem_reserved_page_proof_present') is True and
          extended.get('device_mapping_verified') is False and
          extended.get('gpu_execution') is False,
          'GPU candidate SMEM/protection audit failed')
    proof = extended.get('smem_core_symbols', [])
    _need(isinstance(proof, list) and len(proof) == 2 and
          {row.get('symbol') for row in proof if isinstance(row, dict)} == set(_V381_SMEM) and
          all(isinstance(row, dict) and
              (row.get('bytes'), row.get('sha256')) == _V381_SMEM.get(row.get('symbol'))
              for row in proof),
          'Missing or changed built-in SMEM core proof')
    return result


def verify_previous_baseline(previous_dir, baseline, current_boot_id, live_before, serial):
    """Verify prior candidate pstore archival across warm or cold-power-loss Recovery."""
    previous_dir = Path(previous_dir).resolve()
    _need(isinstance(baseline, dict) and baseline.get('serial') == serial and
          'error' not in baseline, 'Previous baseline summary invalid or failed')
    prev_after = baseline.get('pstore_after')
    _need(isinstance(prev_after, dict) and 'dmesg-ramoops-0' in prev_after,
          'Previous baseline missing archived slot0 record')
    archive_dir = previous_dir / 'pstore-after'
    for name, expected_sha in sorted(prev_after.items()):
        archived = archive_dir / name
        _need(archived.is_file() and not archived.is_symlink(),
              'Missing archived previous pstore file: ' + name)
        raw = archived.read_bytes()
        _need(raw and hashlib.sha256(raw).hexdigest() == expected_sha,
              'Archived previous pstore digest mismatch: ' + name)
    prev_boot_id = baseline.get('post_boot_id')
    _need(isinstance(prev_boot_id, str) and len(prev_boot_id) == 36,
          'Previous baseline missing valid post_boot_id')
    if current_boot_id == prev_boot_id:
        _need(live_before == prev_after and 'dmesg-ramoops-0' in live_before,
              'Live pstore drifted within same Recovery boot_id')
        return {
            'mode': 'same_recovery_boot',
            'previous_post_boot_id': prev_boot_id,
            'previous_pstore_archive_verified': True,
        }
    # Cold power loss into Recovery clears volatile DRAM ramoops. Refuse if
    # an unrecorded boot left any unreviewed pstore entry on a new boot_id.
    _need(live_before == {},
          'Unexpected live pstore entries on changed Recovery boot_id; inspect before flash')
    return {
        'mode': 'cold_recovery_after_verified_archive',
        'previous_post_boot_id': prev_boot_id,
        'current_pre_boot_id': current_boot_id,
        'previous_pstore_archive_verified': True,
    }
