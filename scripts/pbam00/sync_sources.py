#!/usr/bin/env python3
"""Check or explicitly apply the current PBAM00 driver overlay to restored XNU."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

from sync_core import plan_core_updates

ROOT = Path(__file__).resolve().parents[2]
OVERLAY = ROOT / 'drivers/pbam00'


def sync_sources(target, apply=False):
    target = target.absolute()
    if target.resolve() != target:
        raise ValueError('XNU target must not traverse a symbolic link')
    for marker in ('Makefile', 'osfmk/kern/startup.c',
                   'config/MASTER.arm64.pbam00', 'pexpert/pexpert/arm64/PBAM00.h'):
        if not (target / marker).is_file():
            raise ValueError(f'Not a restored PBAM00 XNU tree: missing {marker}')
    names = subprocess.check_output(
        ['git', '-C', str(ROOT), 'ls-files', '-z', '--', 'drivers/pbam00'])
    pairs = []
    for name in names.decode().split('\0'):
        if not name:
            continue
        source = ROOT / name
        relative = source.relative_to(OVERLAY)
        if relative.parts[0] not in ('bsd', 'config', 'iokit', 'pexpert'):
            continue
        dest = target / relative
        if source.resolve() != source or dest.resolve() != dest:
            raise ValueError(f'Overlay paths must not traverse symbolic links: {relative}')
        pairs.append((source, dest))
    if not pairs:
        raise ValueError('No tracked PBAM00 driver files found')
    core_updates = plan_core_updates(target)
    # Validate every path before making any changes. --apply is explicit because
    # it replaces these board files; it never edits the immutable v369 patch.
    different = [(src, dst) for src, dst in pairs
                 if not dst.is_file() or src.read_bytes() != dst.read_bytes()]
    if core_updates and not apply:
        raise ValueError("Current core differs; review local edits, then run sync_sources.py --apply TARGET")
    for source, dest in different:
        print(f'{"APPLY" if apply else "MISMATCH"} {dest.relative_to(target)}', flush=True)
        if apply:
            dest.parent.mkdir(parents=True, exist_ok=True)
            fd, temporary = tempfile.mkstemp(prefix='.pbam-overlay-', dir=dest.parent)
            try:
                with os.fdopen(fd, 'wb') as output:
                    output.write(source.read_bytes())
                shutil.copymode(source, temporary)
                os.replace(temporary, dest)
            finally:
                if os.path.exists(temporary):
                    os.unlink(temporary)
    for dest, data in core_updates:
        print(f'APPLY_CORE {dest.relative_to(target)}', flush=True)
        fd, temporary = tempfile.mkstemp(prefix='.pbam-core-', dir=dest.parent)
        try:
            with os.fdopen(fd, 'wb') as output:
                output.write(data)
            shutil.copymode(dest, temporary)
            os.replace(temporary, dest)
        finally:
            if os.path.exists(temporary):
                os.unlink(temporary)
    if plan_core_updates(target):
        raise ValueError('Core overlay verification failed')
    if different and not apply:
        raise ValueError('Current drivers differ; review local edits, then run sync_sources.py --apply TARGET')
    for source, dest in pairs:
        if source.read_bytes() != dest.read_bytes():
            raise ValueError(f'Overlay verification failed: {dest}')
    print(f'CURRENT_PBAM00_SOURCES_OK files={len(pairs)} updated={len(different) if apply else 0} core_updated={len(core_updates)}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--apply', action='store_true', help='replace board files with the tracked overlay')
    parser.add_argument('target', nargs='?', type=Path,
                        default=Path(os.environ.get('PBAM_XNU_SRC', '/root/pbam00-build/ios16-board-live-v1')))
    args = parser.parse_args()
    try:
        sync_sources(args.target, args.apply)
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f'ERROR: {exc}\n')


if __name__ == '__main__':
    main()
