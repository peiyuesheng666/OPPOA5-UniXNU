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


def load_v380_audit(root, image):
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
    _need(digest.hexdigest() == _V380['boot'], 'Not the corrected audited v380 image')
    folder = root / _V380_FOLDER
    audit = _pinned_json(root, folder / 'v380-final-candidate-audit.json', _V380['audit'])
    extended = _pinned_json(root, folder / 'extended-final-audit-r2.json', _V380['extended'])
    _need(audit.get('passed') is True and audit.get('boot_sha256') == _V380['boot'] and
          audit.get('kernel_sha256') == _V380['kernel'] and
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
          adt.get('boot_sha256') == _V380['boot'] and adt.get('phone_tested') is False,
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
    return audit, str((folder / 'v380-final-candidate-audit.json').relative_to(root)), \
        str((folder / 'extended-final-audit-r2.json').relative_to(root))
