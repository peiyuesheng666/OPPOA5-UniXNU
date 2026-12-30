"""Fresh, unselected offline Shim -> FD -> SEC guard-epoch chain.
No Android boot image, deployment, phone access or RAM reclamation.
"""
from pathlib import Path
import argparse, datetime, hashlib, json, os, re, secrets, shutil, subprocess, sys, traceback
from disk_temp import disk_build_command
from a35_image import shim_layout
from native_image_build_binding import generate
from stage_guard_epoch_profile import stage, PKG

ROOT = Path(__file__).resolve().parents[2]
BASE = ROOT / 'out/test-logs/bound-native-image-20261225T080735627641Z'
MU = Path('/root/pbam00-build/cfb93724a06ff86ff5ba971413368a7809ee42a5')
HOLD = '1d50b8fc88a5af8346f0b25398f7e734aaed7cc5a6112053361685f219d98576'
KERNEL = '27ceb6c9a7a058d6f408c7b6481b2420a391ff1a22ebe2623719aef1a774fc8b'
GUID = '0616d581-72e5-4291-a33e-9562ad8281a2'

def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--retire-entry', action='store_true', help='Explicit DEBUG early-vector/GPR-SIMD entry; no reclaim or phone promotion')
    args = ap.parse_args()
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S%fZ')
    d = ROOT / 'out/test-logs' / ('guard-epoch-chain-' + stamp)
    d.mkdir()
    ws = Path('/root/pbam00-build') / d.name
    m = dict(passed=False, workspace=str(ws), device_access=False, camera_access=False,
             phone_eligible=False, android_boot_created=False, runtime_verified=False,
             xnu_executed=False, reclaim_enabled=False, watchdog_runtime_verified=False,
             binding_rebuilt=False, firmware_packaged=False, iterations=[], commands=[],
             baseline=str(BASE.relative_to(ROOT)), retired_entry=args.retire_entry)
    def run(label, cmd, cwd=ROOT, env=None, timeout=360):
        cmd = list(map(str, cmd))
        (d / (label + '-command.json')).write_text(json.dumps(cmd, indent=2))
        with (d / (label + '.stdout')).open('wb') as out, (d / (label + '.stderr')).open('wb') as err:
            pr = subprocess.Popen(cmd, cwd=cwd, env=env, stdout=out, stderr=err, start_new_session=True)
            try:
                rc = pr.wait(timeout=timeout)
            except subprocess.TimeoutExpired:
                import signal
                os.killpg(pr.pid, signal.SIGTERM)
                try:
                    pr.wait(timeout=8)
                except subprocess.TimeoutExpired:
                    os.killpg(pr.pid, signal.SIGKILL)
                    pr.wait(timeout=8)
                m['commands'].append(dict(label=label, returncode=pr.returncode, timed_out=True))
                raise
        m['commands'].append(dict(label=label, returncode=rc))
        print(label, rc, flush=True)
        if rc:
            raise RuntimeError(label + ' failed: ' + str(rc))
        return (d / (label + '.stdout')).read_text()
    def invariants():
        for name, want in bm['source_sha256'].items():
            assert sha(ROOT / name) == want, name
        assert sha(ROOT / 'out/test-logs/PSTORE_LAYOUT_HOLD.json') == HOLD
        assert sha(ROOT / 'out/8792/kernel.macho') == KERNEL
    try:
        bm = json.loads((BASE / 'manifest.json').read_text())
        assert bm['passed'] and not bm['phone_eligible']
        invariants()
        prior = Path(bm['workspace'])
        assert not ws.exists()
        ws.mkdir()
        for name in ('Platforms', 'Resources', 'BootShim', 'libfdt'):
            shutil.copytree(prior / name, ws / name)
        (ws / 'Conf').mkdir()
        for name in ('target.txt', 'tools_def.txt', 'build_rule.txt'):
            shutil.copy2(prior / 'Conf' / name, ws / 'Conf' / name)
        # The final periodic config, not its earlier pre-staging counterpart.
        for p in (BASE / 'effective-periodic').rglob('*'):
            if p.is_file():
                rel = p.relative_to(BASE / 'effective-periodic')
                assert sha(ws / PKG / rel) == sha(p), str(rel)
        for rel in ('BootShim/entry.S', 'BootShim/shim.ld', PKG + '/Sec/BoardEntry.S',
                    PKG + '/Sec/BoardLayout.h', PKG + '/Sec/BoundImageSec.inf'):
            assert sha(ws / rel) == sha(ROOT / 'uefi-pbam00' / rel), rel
        m['stage'] = stage(ws)
        if args.retire_entry:
            from stage_retired_sec_entry import stage as retire_stage
            m['entry_stage'] = retire_stage(ws)
        # The former generated binding must not survive in the source ledger.
        generated = ws / PKG / 'Sec/NativeImageBoundGenerated.h'
        assert generated.is_file()
        m['replaced_generated_header_sha256'] = sha(generated)
        generated.unlink()
        ledger = {'protected/' + k: v for k, v in bm['source_sha256'].items()}
        for p in sorted(ws.rglob('*')):
            if not p.is_file():
                continue
            rel = str(p.relative_to(ws))
            key = 'effective/' + rel
            ledger[key] = sha(p)
            dest = d / 'inputs' / key
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(p, dest)
        for name in ('disk_temp.py', 'build_guard_epoch_chain.py', 'stage_guard_epoch_profile.py',
                     'native_image_build_binding.py', 'a35_image.py', 'guard_epoch_package.py',
                     'audit_guard_epoch.py', 'audit_boot_carrier_native.py',
                     *(['stage_retired_sec_entry.py'] if args.retire_entry else [])):
            p = ROOT / 'UniXNU-pbam00/scripts' / name
            key = 'tools/' + name
            ledger[key] = sha(p)
            dest = d / 'inputs' / key
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(p, dest)
        for name in ('pass-1-firmware-command.json', 'pass-1-shim-command.json'):
            key = 'baseline-command/' + name
            ledger[key] = sha(BASE / name)
            dest = d / 'inputs' / key
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(BASE / name, dest)
        m['source_sha256'] = ledger
        m['protected_source_sha256'] = bm['source_sha256']
        m['effective_inputs'] = sum(k.startswith('effective/') for k in ledger)
        env = dict(os.environ, WORKSPACE=str(ws), EDK_TOOLS_PATH=str(MU / 'BaseTools'),
                   CONF_PATH=str(ws / 'Conf'),
                   PACKAGES_PATH=os.pathsep.join(map(str, [ws, ROOT / 'refs/unixnu-src/package',
                                                         ROOT / 'refs/darwinboot', MU])),
                   PYTHON_COMMAND='python3', GCCNOLTO_AARCH64_PREFIX='aarch64-linux-gnu-',
                   SOURCE_DATE_EPOCH='1797978734',
                   PATH=str(MU / 'BaseTools/BinWrappers/PosixLike') + os.pathsep + os.environ['PATH'])
        (d / 'build-environment.json').write_text(json.dumps({k: env[k] for k in
            ('WORKSPACE', 'EDK_TOOLS_PATH', 'CONF_PATH', 'PACKAGES_PATH', 'PYTHON_COMMAND',
             'GCCNOLTO_AARCH64_PREFIX', 'SOURCE_DATE_EPOCH')}, indent=2))
        fwcmd = json.loads((BASE / 'pass-1-firmware-command.json').read_text())
        # Build IPC and temporary files use this workspace's disk, privately.
        fwcmd = disk_build_command(fwcmd, ws, env)
        m['private_shm'] = False
        m['private_disk_ipc'] = True
        m['temporary_directory'] = env['TMPDIR']
        nonce, span = secrets.randbelow(2**32 - 1) + 1, 0xf2000
        m['run_nonce'] = nonce
        for iteration in range(1, 4):
            trial = d / ('pass-' + str(iteration))
            trial.mkdir()
            header, binding = generate(ledger, nonce, span, 'guard-epoch-fresh-full-fd-v1' + ('-retired-entry-v1' if args.retire_entry else ''))
            generated.write_text(header)
            (trial / 'NativeImageBoundGenerated.h').write_text(header)
            (trial / 'binding.json').write_text(json.dumps(binding, indent=2))
            run('pass-' + str(iteration) + '-firmware', fwcmd, ws, env)
            fd = ws / 'Build/PbamBoard/DEBUG_GCCNOLTO/FV/BOARDSEC.fd'
            assert fd.stat().st_size == 0xe0000, 'fixed FD/log geometry required'
            shutil.copy2(fd, trial / 'bound.fd')
            # Embed the archived output of THIS pass, never a baseline/prior FD.
            (trial / 'fd.S').write_text('.section .payload,"a"\n.incbin "' + str(trial / 'bound.fd') + '"\n')
            shimcmd = json.loads((BASE / 'pass-1-shim-command.json').read_text())
            shimcmd = [a.replace(str(prior), str(ws)) for a in shimcmd]
            shimcmd = [('-DPBAM_TRACE_ID=' + str(nonce) + 'U') if a.startswith('-DPBAM_TRACE_ID=') else a for a in shimcmd]
            oldfd = str(BASE / 'pass-1/fd.S')
            assert shimcmd.count(oldfd) == 1
            shimcmd[shimcmd.index(oldfd)] = str(trial / 'fd.S')
            shimcmd[shimcmd.index('-o') + 1] = str(trial / 'bound-shim.elf')
            shimcmd += ['-DPBAM_GUARD_EPOCH', *m['stage']['shim_sources']]
            run('pass-' + str(iteration) + '-shim', shimcmd, ws)
            run('pass-' + str(iteration) + '-binary', ['aarch64-linux-gnu-objcopy', '-O', 'binary', trial / 'bound-shim.elf', trial / 'bound-shim.bin'])
            run('pass-' + str(iteration) + '-symbols', ['aarch64-linux-gnu-nm', trial / 'bound-shim.elf'])
            reloc = run('pass-' + str(iteration) + '-relocations', ['aarch64-linux-gnu-readelf', '-rW', trial / 'bound-shim.elf'])
            for line in reloc.splitlines():
                cols = line.split()
                if len(cols) < 3:
                    continue
                assert 'GOT' not in cols[2], line
                if cols[2].startswith('R_AARCH64_ABS'):
                    assert int(cols[0], 16) == 16 and cols[2] == 'R_AARCH64_ABS64' and cols[4] == 'image_bytes', line
            raw = (trial / 'bound-shim.bin').read_bytes()
            entry, actual = shim_layout(raw)
            assert entry == 64 and len(raw) <= actual <= 0x188000
            syms = {v[2]: int(v[0], 16) for line in (d / ('pass-' + str(iteration) + '-symbols.stdout')).read_text().splitlines() if len(v := line.split()) == 3}
            payload_start, payload_end = syms['payload_start'], syms['payload_end']
            assert raw[payload_start:payload_end] == (trial / 'bound.fd').read_bytes()
            assert payload_end - payload_start == 0xe0000 and syms['image_bytes'] == actual
            assert actual == syms['stack_top'] == payload_end + 0x8000
            m['iterations'].append(dict(iteration=iteration, expected_shim_bytes=span,
                actual_linked_bytes=actual, binding_sha256=binding['binding_sha256'],
                fd_sha256=sha(trial / 'bound.fd'), shim_sha256=sha(trial / 'bound-shim.bin'),
                payload_start=payload_start, payload_end=payload_end))
            if actual == span:
                break
            span = actual
        else:
            raise RuntimeError('fresh chain span did not converge')
        for name in ('bound.fd', 'bound-shim.bin', 'bound-shim.elf', 'binding.json', 'NativeImageBoundGenerated.h'):
            shutil.copy2(trial / name, d / name)
        secdebug = ws / 'Build/PbamBoard/DEBUG_GCCNOLTO/AARCH64' / PKG / 'Sec/BoundImageSec/DEBUG'
        for suffix in ('dll', 'map', 'efi'):
            shutil.copy2(secdebug / ('BoundImageSec.' + suffix), d / ('BoundImageSec.' + suffix))
        ffss = ws / 'Build/PbamBoard/DEBUG_GCCNOLTO/FV/Ffs' / (GUID + 'BoundImageSec')
        assert ffss.is_dir(), ffss
        shutil.copytree(ffss, d / 'packaged-sec')
        ffs = d / 'packaged-sec' / (GUID + '.ffs')
        from guard_epoch_package import verify
        m['packaging'] = verify((d / 'bound.fd').read_bytes(), ffs.read_bytes(),
            (d / 'packaged-sec' / (GUID + '.stripped')).read_bytes(),
            (d / 'BoundImageSec.efi').read_bytes())
        run('final-shim-disassembly', ['aarch64-linux-gnu-objdump', '-d', d / 'bound-shim.elf'])
        run('final-sec-disassembly', ['aarch64-linux-gnu-objdump', '-d', d / 'BoundImageSec.dll'])
        run('final-sec-symbols', ['aarch64-linux-gnu-nm', d / 'BoundImageSec.dll'])
        from audit_guard_epoch import body, edges
        shim = (d / 'final-shim-disassembly.stdout').read_text()
        sec = (d / 'final-sec-disassembly.stdout').read_text()
        prepare = body(shim, 'prepare')
        assert len(edges(prepare, 'PbamArmEpochDebugGuard')) == 1 and not edges(prepare, 'PbamArmDebugGuard')
        assert len(edges(body(shim, 'PbamArmGuardWithEpoch'), 'PbamArmDebugGuard')) == 1
        secmain = body(sec, 'PbamSecMain')
        assert secmain.index('<PbamReserveBoundNativeImage>') < secmain.index('<PbamConsumeGuardEpoch>') < secmain.index('<PbamEnableMmu>')
        invariants()
        for key, want in ledger.items():
            if key.startswith('effective/'):
                assert sha(ws / key.removeprefix('effective/')) == want, key
            elif not key.startswith('protected/'):
                assert sha(d / 'inputs' / key) == want, key
        artifacts = [p for p in d.rglob('*') if p.is_file() and not p.is_relative_to(d / 'inputs')]
        m.update(passed=True, binding_rebuilt=True, firmware_packaged=True,
                 shared_binding_sha256=binding['binding_sha256'], actual_shim_bytes=actual,
                 fd_sha256=sha(d / 'bound.fd'), shim_sha256=sha(d / 'bound-shim.bin'),
                 artifact_sha256={str(p.relative_to(d)): sha(p) for p in artifacts},
                 scope='fresh full FD and Shim bound together; offline compile/package only, not boot execution or carrier ownership')
    except Exception:
        m['error'] = traceback.format_exc()
    (d / 'manifest.json').write_text(json.dumps(m, indent=2) + '\n')
    report = '[WSL full Mu FD + Shim fresh chain / non-phone] ' + ('retired SEC entry / ' if args.retire_entry else '') + 'guard epoch binding/span convergence - '
    report += ('PASS_OFFLINE_CHAIN' if m['passed'] else 'FAIL')
    report += '; evidence ' + str(d.relative_to(ROOT)) + '; no Android boot, device access, RAM reclaim, guard runtime or XNU proof.'
    subprocess.run([sys.executable, ROOT / 'UniXNU-pbam00/scripts/report.py', report], check=True, cwd=ROOT)
    print(json.dumps({k: v for k, v in m.items() if k not in ('source_sha256', 'protected_source_sha256', 'commands', 'artifact_sha256')}, indent=2))
    print('EVIDENCE', d.relative_to(ROOT))
    return 0 if m['passed'] else 1

if __name__ == '__main__':
    raise SystemExit(main())
