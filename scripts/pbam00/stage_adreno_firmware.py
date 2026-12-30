#!/usr/bin/env python3
"""Stage recognized local PBAM00 GPU inputs under ignored out/, byte-for-byte.

Pins identify the previously inventoried vendor inputs, not a manufacturer
signature verdict. ZAP must still follow the original authenticated PAS13 path.
This tool never contacts a device, modifies input files, or publishes binaries.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
# Inventory: android_vendor_OPPO_A5, 9aed2a85c8df971278c6189348713dc754f3d4e5.
INPUTS = {
    'a530_pm4.fw': '6419f35956ec7307af83723fedfba752520bacd8389eda0d0120e185e4cb1d3f',
    'a530_pfp.fw': '7ab3cd917e1f875f6a8387f8bc5efcf11ce9c88542ef2fc3cbda7d4b7b163286',
    'a506_zap.mdt': '95b434a37181066d9d219eac06f0d9971dc61eb0d4be380101fa0c14fcb8c6cf',
    'a506_zap.b00': 'f68aeb6f0a1ec49c4462d878447ba5fe337a4fa0f36c661dd829b982c1541ced',
    'a506_zap.b01': '0de2ddcfac8ce1da06bdd8942d16c7c27ba2bba49e26acfe072f303c9bd9887f',
    'a506_zap.b02': 'fe8dead286927c662da0769589c739f914c130271429701606bd7662e91930fd',
    'a506_zap.elf': '36e57c71411f40cfd85b9831f16b75ba2551c1b661b4eb1176a026c2e52ac77a',
}


def load_inputs(folder):
    folder = folder.absolute()
    if folder.resolve() != folder or not folder.is_dir():
        raise ValueError('Input directory must exist without symbolic links')
    files = {}
    for name, expected in INPUTS.items():
        path = folder / name
        if path.resolve() != path or not path.is_file():
            raise ValueError(f'Missing regular input: {name}')
        if not 0 < path.stat().st_size <= 1024 * 1024:
            raise ValueError(f'Unexpected input size: {name}')
        data = path.read_bytes()
        if hashlib.sha256(data).hexdigest() != expected:
            raise ValueError(f'Unrecognized input bytes: {name}')
        files[name] = data
    return files


def destination(output):
    output = output.absolute()
    private_root = ROOT / 'out'
    if private_root.resolve() != private_root or output.resolve() != output:
        raise ValueError('Output must not traverse symbolic links')
    if not output.is_relative_to(private_root) or output == private_root:
        raise ValueError('Output must be a subdirectory of this project out/')
    relative = str(output.relative_to(ROOT))
    ignored = subprocess.run(['git', '-C', str(ROOT), 'check-ignore', '-q', '--', relative])
    if ignored.returncode != 0:
        raise ValueError('Output must be ignored by Git')
    tracked = subprocess.check_output(
        ['git', '-C', str(ROOT), 'ls-files', '-z', '--', relative])
    if tracked:
        raise ValueError('Output contains tracked paths')
    return output


def verify_output(output, files):
    if not output.is_dir() or output.resolve() != output:
        raise ValueError('Existing output is not a regular directory')
    if {p.name for p in output.iterdir()} != set(files) | {'manifest.json'}:
        raise ValueError('Existing output has unexpected or missing entries')
    for name, data in files.items():
        path = output / name
        if path.resolve() != path or not path.is_file() or path.read_bytes() != data:
            raise ValueError(f'Existing output differs: {name}; refusing overwrite')
    manifest_path = output / 'manifest.json'
    if manifest_path.resolve() != manifest_path or not manifest_path.is_file():
        raise ValueError('Manifest is not a regular file')
    manifest = json.loads(manifest_path.read_text())
    if (manifest.get('format') != 'pbam00-local-adreno-inputs-v1' or
            manifest.get('sha256') != INPUTS or
            manifest.get('sizes') != {name: len(data) for name, data in files.items()}):
        raise ValueError('Existing output manifest does not match pinned inputs')


def stage(source, output):
    output = destination(output)
    files = load_inputs(source)  # Validate every input before any output mutation.
    if output.exists():
        verify_output(output, files)
        return output, False
    # Private staging is on the same disk/parent for atomic directory publication.
    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = Path(tempfile.mkdtemp(prefix='.adreno-inputs-', dir=output.parent))
    try:
        os.chmod(temporary, 0o700)
        for name, data in files.items():
            path = temporary / name
            with path.open('xb') as stream:
                stream.write(data)
                stream.flush()
                os.fsync(stream.fileno())
            path.chmod(0o600)
        manifest = {
            'format': 'pbam00-local-adreno-inputs-v1',
            'sha256': INPUTS,
            'sizes': {name: len(data) for name, data in files.items()},
            'source': str(source.absolute()),
            'zap_authentication': 'not performed; original PAS13 path still required',
            'gpu_execution': False,
        }
        (temporary / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
        verify_output(temporary, files)
        if output.exists():
            raise ValueError('Output appeared during staging; refusing overwrite')
        # A single owner must serialize this tool with builds/tests in the project.
        temporary.rename(output)
    finally:
        if temporary.exists():
            if temporary.parent.resolve() != output.parent.resolve():
                raise ValueError('Refusing cleanup outside staging parent')
            shutil.rmtree(temporary)
    verify_output(output, files)
    return output, True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', required=True, type=Path,
                        help='Existing local vendor proprietary/firmware directory')
    parser.add_argument('--output', type=Path, default=ROOT / 'out/adreno-firmware',
                        help='New or already matching directory under ignored out/')
    args = parser.parse_args()
    try:
        output, created = stage(args.source, args.output)
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        parser.exit(1, f'ERROR: {error}\n')
    print(json.dumps({'status': 'LOCAL_INPUTS_READY', 'output': str(output),
                      'created': created, 'files': len(INPUTS),
                      'gpu_execution': False, 'device_operations': False}))


if __name__ == '__main__':
    main()
