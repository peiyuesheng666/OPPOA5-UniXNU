#!/usr/bin/env python3
"""Preview retired PBAM00 images. Use --apply only between test rounds."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
from datetime import datetime, timezone

ROOT = Path(__file__).resolve().parents[2]
LOGS = ROOT / 'out/test-logs'
EVIDENCE = LOGS / 'v152-irq-witness-20261228T073428Z'
BOOT = 'sec-uefi-boot.img'
BASELINE = '12e164febb5d3c08a8facbe93708efe22a9d031f785d898dbe757c8253229b9b'


def read(path):
    return json.loads(path.read_text(encoding='utf-8'))


def retired():
    if LOGS.resolve() != LOGS:
        raise RuntimeError('unexpected test-logs root')
    rounds = []
    for path in EVIDENCE.glob('v*/summary.json'):
        match = re.fullmatch(r'v(\d+)([a-z]*)', path.parent.name)
        if not match or int(match[1]) < 312:
            continue
        s = read(path)
        if s.get('serial') != 'b658f72c' or not s.get('post_boot_id'):
            continue
        rounds.append((int(match[1]), match[2], s))
    rounds.sort(key=lambda x: x[:2])
    if len(rounds) <= 10:
        return
    cutoff = rounds[-10][0]
    protected = {s['image_sha256'] for _, _, s in rounds[-10:]} | {BASELINE}
    refs = subprocess.check_output(['git', 'grep', '-hE',
        '(phone-stream-probe-candidate|carrier-image-data)-[0-9]', '--',
        'scripts', 'UniXNU-pbam00/scripts'], cwd=ROOT)
    seen = set()
    for number, suffix, s in rounds:
        if number >= cutoff or s['image_sha256'] in protected:
            continue
        if not re.fullmatch(r'out/test-logs/phone-stream-probe-candidate-\d{8}T\d{12}Z/' + re.escape(BOOT), s['image']):
            continue
        boot = ROOT / s['image']
        if not boot.is_file() or boot.resolve() != boot or boot in seen:
            continue
        seen.add(boot)
        m = read(boot.parent / 'manifest.json')
        if not (m.get('passed') and m['candidate_path'] == s['image'] and
                m['boot_sha256'] == s['image_sha256'] and
                re.fullmatch(r'out/test-logs/carrier-image-data-\d{8}T\d{12}Z', m['data'])):
            continue
        data = ROOT / m['data']
        if data.resolve() != data or data.name.encode() in refs or boot.parent.name.encode() in refs:
            continue
        d = read(data / 'manifest.json')
        if not d.get('passed') or d['chain'] != m['chain']:
            continue
        files = [(boot, m['boot_bytes'], m['boot_sha256']),
                 (data / 'expanded-carrier.Image', d['image_bytes'], d['source_image_sha256']),
                 (data / 'kernel-component.data', d['gzip_component_bytes'], d['gzip_component_sha256'])]
        for file, size, digest in reversed(files):
            if file.is_file() and file.resolve() == file and file.stat().st_size == size:
                yield f'v{number}{suffix}', file, size, digest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--apply', action='store_true')
    apply = parser.parse_args().apply
    mode = 'apply' if apply else 'preview'
    stamp = datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%S%fZ')
    log = LOGS / f'image-retention-{mode}-{stamp}.md'
    before = shutil.disk_usage(ROOT).free
    count = total = 0
    result = 'FAILED'
    try:
        with log.open('x') as out:
            print(f'# Image retention: {mode}\n\nFree before: {before} bytes\n', file=out)
            for tag, file, size, digest in list(retired()):
                if apply:
                    with file.open('rb') as src:
                        check = hashlib.sha256()
                        for block in iter(lambda: src.read(1024 * 1024), b''):
                            check.update(block)
                    if check.hexdigest() != digest or file.resolve() != file:
                        raise RuntimeError(f'changed file: {file}')
                    file.unlink()
                print(f'- {tag} {size} {digest} `{file.relative_to(ROOT)}`', file=out, flush=True)
                count += 1
                total += size
            result = 'OK'
    except Exception as exc:
        with log.open('a') as out:
            print(repr(exc), file=out)
        raise
    finally:
        after = shutil.disk_usage(ROOT).free
        summary = f'{mode} {result}: files={count} bytes={total} free={before}->{after} delta={after-before}'
        with log.open('a') as out:
            print('\n' + summary, file=out)
        print(summary, log.relative_to(ROOT))
        subprocess.run(['python3', 'UniXNU-pbam00/scripts/report.py',
                        f'[WSL/local] Image retention — {summary}; {log.relative_to(ROOT)}'],
                       cwd=ROOT, check=True)


if __name__ == '__main__':
    main()
