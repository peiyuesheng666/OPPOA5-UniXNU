#!/usr/bin/env python3
"""Plan hash-pinned current core patches, independently of immutable v369."""
import hashlib
import json
from pathlib import Path, PurePosixPath
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def digest(data):
    return hashlib.sha256(data).hexdigest()


def safe_path(root, name):
    if not isinstance(name, str) or not name or '\\' in name:
        raise ValueError('Invalid core path')
    relative = PurePosixPath(name)
    if relative.is_absolute() or '..' in relative.parts or str(relative) != name:
        raise ValueError(f'Unsafe core path: {name}')
    path = root / name
    if path.resolve() != path:
        raise ValueError(f'Core path traverses a symbolic link: {name}')
    return path


def plan_core_updates(target, repository=ROOT):
    """Validate all patches and preimages before returning any writes.

    Each patch is one atomic logical change. Reject mixed/unknown preimages;
    never overwrite local core edits or modify the immutable v369 patch.
    """
    target = Path(target).absolute()
    repository = Path(repository).absolute()
    if target.resolve() != target or repository.resolve() != repository:
        raise ValueError('Core roots must not traverse symbolic links')
    manifest_path = safe_path(repository, 'patches/xnu/current/manifest.json')
    if not manifest_path.exists():
        return []
    manifest = json.loads(manifest_path.read_text())
    if manifest.get('format') != 1 or not isinstance(manifest.get('patches'), list):
        raise ValueError('Unsupported current core manifest')
    planned, seen = [], set()
    for entry in manifest['patches']:
        patch_path = safe_path(repository / 'patches/xnu/current', entry['file'])
        patch_data = patch_path.read_bytes()
        if digest(patch_data) != entry['sha256']:
            raise ValueError(f'Core patch hash mismatch: {entry["file"]}')
        files = entry['files']
        if not files:
            raise ValueError('Empty core patch')
        paths = [item['path'] for item in files]
        if len(set(paths)) != len(paths) or seen.intersection(paths):
            raise ValueError('Overlapping current core patches')
        for name in paths:
            if not (name.startswith('osfmk/') or name.startswith('bsd/kern/')):
                raise ValueError(f'Not a core source path: {name}')
            if not name.endswith(('.c', '.h')):
                raise ValueError(f'Not a C core source: {name}')
            safe_path(target, name)
        seen.update(paths)
        # Only ordinary same-path unified diffs, no creation/deletion/rename.
        before, after = [], []
        for line in patch_data.decode().splitlines():
            if line.startswith('--- '):
                before.append(line[4:].split('\t')[0])
            elif line.startswith('+++ '):
                after.append(line[4:].split('\t')[0])
        if before != ['a/' + p for p in paths] or after != ['b/' + p for p in paths]:
            raise ValueError('Core patch paths differ from manifest')
        inputs = [(safe_path(target, item['path']), item) for item in files]
        contents = [path.read_bytes() for path, _ in inputs]
        hashes = [digest(data) for data in contents]
        if hashes == [item['current_sha256'] for item in files]:
            continue
        if hashes != [item['base_sha256'] for item in files]:
            raise ValueError(f'Unknown or partially applied core preimage: {entry["file"]}')
        with tempfile.TemporaryDirectory(prefix='pbam-core-') as temporary:
            work = Path(temporary)
            for (_, item), data in zip(inputs, contents):
                dest = work / item['path']
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_bytes(data)
            result = subprocess.run(['patch', '-p1', '--batch', '--forward',
                                     '--fuzz=0', '--no-backup-if-mismatch'],
                                    input=patch_data, cwd=work, capture_output=True)
            if result.returncode:
                raise ValueError('Core patch failed: ' + result.stdout.decode(errors='replace')
                                 + result.stderr.decode(errors='replace'))
            actual = sorted(str(p.relative_to(work)) for p in work.rglob('*') if p.is_file())
            if actual != sorted(paths):
                raise ValueError('Core patch created unlisted files')
            for path, item in inputs:
                data = (work / item['path']).read_bytes()
                if digest(data) != item['current_sha256']:
                    raise ValueError(f'Core postimage hash mismatch: {item["path"]}')
                planned.append((path, data))
    return planned
