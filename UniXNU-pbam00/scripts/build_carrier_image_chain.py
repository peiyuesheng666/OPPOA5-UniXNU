"""Fresh opt-in expanded Image v2 Shim -> FD -> SEC reserve chain.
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
HOLD = 'ed5cf0ccf1cd018afdc4e8cd7efeb83c7e69c9b8e93e90a0dee2f642dabafddb'
KERNEL = '27ceb6c9a7a058d6f408c7b6481b2420a391ff1a22ebe2623719aef1a774fc8b'
GUID = '0616d581-72e5-4291-a33e-9562ad8281a2'

# These are pre-existing, narrowly reviewed source deltas in the shared workspace.
# Keep the baseline manifest immutable while requiring exact hashes for them.
CONTROLLED_WORKTREE_DELTAS = {
    'uefi-pbam00/Platforms/OPPO/pbam00Pkg/Library/MemoryMapLib/OwnedRam.c': 'cee3d6c21ddad5121baa04114c59646817c9542792073fe40403787e43d426dc',
    'uefi-pbam00/Platforms/OPPO/pbam00Pkg/Library/MemoryMapLib/OwnedRam.h': '112db013150c6a11a21189682ec9602726f33a772b70e82a1d767e6e21b9d24b',
    'uefi-pbam00/Platforms/OPPO/pbam00Pkg/Sec/BoardLayout.h': 'c40447e5c0b42d39a85c4c1b5077bf2ddb640b7368b53ceab414f6f6899fbd53',
}

def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--retire-entry', action='store_true', help='Explicit DEBUG early-vector/GPR-SIMD entry; no reclaim or phone promotion')
    ap.add_argument('--sparse-read', action='store_true', help='DEBUG post-MMU resident-only RO/XP mapping; retains whole Image reservation')
    ap.add_argument('--sparse-ramdisk', action='store_true', help='DEBUG reserved dual-FDT entry, real RAMdisk/FAT, offline observer; implies sparse-read')
    ap.add_argument('--sparse-loader',action='store_true',help='DEBUG normal DXE DarwinBoot protocol consumer; implies sparse-ramdisk, no RAM expansion')
    ap.add_argument('--fresh-dxe-stack',action='store_true',help='DEBUG non-returning reserved-SEC-stack retirement before original DXE loader; requires sparse-loader')
    ap.add_argument('--fresh-carrier-context',action='store_true',help='DEBUG reconstruct bound runtime inputs on retired SEC stack; requires fresh-dxe-stack; no reclaim')
    ap.add_argument('--qemu-carrier-handoff',action='store_true',help='QEMU-only XNU8792 ABI and actual CPU/Timer before loader; requires model-head-release')
    ap.add_argument('--qemu-carrier-head-release',action='store_true',help='QEMU-only explicit local late loader hook; requires qemu-carrier-ram-test')
    ap.add_argument('--qemu-carrier-ram-test',action='store_true',help='QEMU ONLY exclusive-loaded-Image fixture; actual RAM test/HOB integration; never phone eligible')
    ap.add_argument('--retire-cpu-roots',action='store_true',help='DEBUG primary-EL1 dormant-root retirement; requires fresh-carrier-context')
    ap.add_argument('--load-witness',action='store_true',help='DEBUG source pattern diagnostic, stops in Shim before FV copy; no reclaim')
    ap.add_argument('--compact-load-witness', action='store_true', help='Explicit v2 unit-stride full-range witness, no guard change')
    ap.add_argument('--cached-witness-reader',action='store_true',help='v2 full-page validated private reader cache; requires compact witness')
    ap.add_argument('--direct-witness-reader',action='store_true',help='native full-word scan with private result accumulation; requires compact witness')
    ap.add_argument('--phone-loader-diagnostic',action='store_true',help='DEBUG real phone bounded file/loader diagnostic; excludes all QEMU/RAM reclaim flags')
    ap.add_argument('--phone-fresh-context-diagnostic',action='store_true',help='Explicit phone fresh-stack/context and five-root retirement; no RAM reclaim or XNU entry')
    ap.add_argument("--phone-carrier-dma-observation",action="store_true",help="Explicit phone same-epoch USB+SDCC read-only observation, stops before DXE")
    ap.add_argument("--phone-psci-observation", action="store_true", help="Standard read-only PSCI queries, terminal before DXE")
    ap.add_argument("--phone-lifecycle-observation", action="store_true", help="Same-epoch AP+USB+SDCC+DBM read-only observation, terminal before DXE")
    ap.add_argument("--phone-boot-ram-experiment", action="store_true",
                    help="BUILD ONLY: independent 288MiB RAM test/publication; held as NX data; NOT deployable")
    ap.add_argument("--uefi-arena-64m", action="store_true",
                    help="DEBUG layout: use a 64 MiB SEC/HOB arena; no ownership or deployment claim")
    ap.add_argument('--stream-kernel-experiment', action='store_true',
                    help='BUILD/MODEL ONLY: DEBUG standalone Mach-O streaming in the 64MiB arena; never phone eligible')
    ap.add_argument('--phone-stream-probe', action='store_true',
                    help='DEBUG phone-only 64MiB streaming probe (CarrierPhoneLoaderDxe + XNU8792 ABI + span metrics); stops before EBS/XNU')
    ap.add_argument('--phone-stream-xnu', action='store_true',
                    help='DEBUG phone-only 64MiB streaming + real ExitBootServices + DarwinEnter into XNU; implies --phone-stream-probe')
    args = ap.parse_args()
    from phone_context_profile import configure
    try: configure(args)
    except ValueError as error: ap.error(str(error))
    if args.stream_kernel_experiment:
        if not (args.uefi_arena_64m and args.sparse_loader and args.retire_cpu_roots):
            ap.error('--stream-kernel-experiment requires --uefi-arena-64m --sparse-loader --retire-cpu-roots')
        if any((args.qemu_carrier_handoff, args.qemu_carrier_head_release, args.qemu_carrier_ram_test, args.load_witness, args.compact_load_witness, args.cached_witness_reader, args.direct_witness_reader)):
            ap.error('stream experiment excludes source RAM release and witness/handoff fixtures')
    if args.phone_stream_xnu:
        args.phone_stream_probe = True
    if args.phone_stream_probe:
        if not (args.uefi_arena_64m and args.sparse_loader and args.retire_cpu_roots and args.stream_kernel_experiment):
            ap.error('--phone-stream-probe requires --uefi-arena-64m --sparse-loader --retire-cpu-roots --stream-kernel-experiment')
        if any((args.phone_loader_diagnostic, args.phone_fresh_context_diagnostic, args.phone_boot_ram_experiment, args.phone_carrier_dma_observation, args.phone_psci_observation, args.phone_lifecycle_observation)):
            ap.error('--phone-stream-probe is mutually exclusive with other phone diagnostic flags')
    if args.cached_witness_reader and not args.compact_load_witness:ap.error('--cached-witness-reader requires --compact-load-witness')
    if args.direct_witness_reader and (not args.compact_load_witness or args.cached_witness_reader):ap.error('--direct-witness-reader requires compact and excludes cached reader')
    args.load_witness = args.load_witness or args.compact_load_witness
    if args.load_witness and (args.sparse_read or args.sparse_ramdisk or args.sparse_loader or args.fresh_dxe_stack):ap.error('--load-witness is a separate pre-SEC diagnostic')
    if args.qemu_carrier_handoff and not args.qemu_carrier_head_release:ap.error('--qemu-carrier-handoff requires --qemu-carrier-head-release')
    if args.qemu_carrier_head_release and not args.qemu_carrier_ram_test:ap.error('--qemu-carrier-head-release requires --qemu-carrier-ram-test')
    if args.qemu_carrier_ram_test and not args.retire_cpu_roots:ap.error('--qemu-carrier-ram-test requires --retire-cpu-roots')
    if args.retire_cpu_roots and not args.fresh_carrier_context:ap.error('--retire-cpu-roots requires --fresh-carrier-context')
    if args.fresh_carrier_context and not args.fresh_dxe_stack:ap.error('--fresh-carrier-context requires --fresh-dxe-stack')
    if args.fresh_dxe_stack and not args.sparse_loader:ap.error('--fresh-dxe-stack requires --sparse-loader')
    args.sparse_ramdisk = args.sparse_ramdisk or args.sparse_loader
    args.sparse_read = args.sparse_read or args.sparse_ramdisk
    args.retire_entry = True  # New opt-in file always stages retired DEBUG entry.
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S%fZ')
    d = ROOT / 'out/test-logs' / ('carrier-image-chain-' + stamp)
    d.mkdir()
    ws = Path('/root/pbam00-build') / d.name
    m = dict(passed=False, workspace=str(ws), device_access=False, camera_access=False,
             phone_eligible=False, android_boot_created=False, runtime_verified=False,
             xnu_executed=False, reclaim_enabled=False, watchdog_runtime_verified=False, sparse_read=args.sparse_read, sparse_ramdisk=args.sparse_ramdisk, sparse_loader=args.sparse_loader,
             binding_rebuilt=False, firmware_packaged=False, iterations=[], commands=[],
             phone_boot_ram_experiment=args.phone_boot_ram_experiment, uefi_arena_64m=args.uefi_arena_64m,
             stream_kernel_experiment=args.stream_kernel_experiment,
             phone_stream_probe=args.phone_stream_probe,
             phone_stream_xnu=args.phone_stream_xnu,
             controlled_worktree_deltas=CONTROLLED_WORKTREE_DELTAS,
             phone_lifecycle_observation=args.phone_lifecycle_observation, phone_psci_observation=args.phone_psci_observation, phone_carrier_dma_observation=args.phone_carrier_dma_observation, phone_fresh_context_diagnostic=args.phone_fresh_context_diagnostic, baseline=str(BASE.relative_to(ROOT)), retired_entry=args.retire_entry, fresh_dxe_stack=args.fresh_dxe_stack, fresh_carrier_context=args.fresh_carrier_context, retire_cpu_roots=args.retire_cpu_roots, qemu_carrier_ram_test=args.qemu_carrier_ram_test,qemu_carrier_head_release=args.qemu_carrier_head_release,qemu_carrier_handoff=args.qemu_carrier_handoff, load_witness=args.load_witness, compact_load_witness=args.compact_load_witness,cached_witness_reader=args.cached_witness_reader,direct_witness_reader=args.direct_witness_reader)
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
    additive_sources = {}
    def invariants():
        for name, want in bm['source_sha256'].items():
            if name in additive_sources:
                assert additive_sources[name]['before'] == want, name
                assert sha(ROOT / name) == additive_sources[name]['after'], name
            else:
                current = sha(ROOT / name)
                if name in CONTROLLED_WORKTREE_DELTAS:
                    assert current == CONTROLLED_WORKTREE_DELTAS[name], name
                else:
                    assert current == want, name
        assert sha(ROOT / 'out/test-logs/PSTORE_LAYOUT_HOLD.json') == HOLD
        assert sha(ROOT / 'out/8792/kernel.macho') == KERNEL
    try:
        if args.phone_boot_ram_experiment:
            from stage_carrier_phone_boot_ram import reviewed_additions
            additive_sources = reviewed_additions(BASE,d)
            m['reviewed_additive_sources'] = additive_sources
        bm = json.loads((BASE / 'manifest.json').read_text())
        assert bm['passed'] and not bm['phone_eligible']
        invariants()
        prior = Path(bm['workspace'])
        assert not ws.exists()
        ws.mkdir()
        for name in ('Platforms', 'Resources', 'BootShim', 'libfdt'):
            shutil.copytree(prior / name, ws / name)
        (ws / 'Conf').mkdir()
        # Overlay only the exact, pre-reviewed worktree deltas; all other files remain pinned to the baseline.
        for rel in CONTROLLED_WORKTREE_DELTAS:
            source_rel = Path(rel).relative_to('uefi-pbam00')
            target = ws / source_rel
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / rel, target)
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
        from stage_carrier_image_profile import stage as carrier_stage
        m['carrier_stage'] = carrier_stage(ws, sparse_read=args.sparse_read, arena_64m=args.uefi_arena_64m)
        if args.sparse_ramdisk:
            from stage_carrier_ramdisk_profile import stage as ramdisk_stage
            m['ramdisk_stage'] = ramdisk_stage(ws,loader=args.sparse_loader)
        if args.stream_kernel_experiment:
            from stage_stream_kernel_experiment import stage as stream_stage
            m['stream_kernel_stage'] = stream_stage(ws)
        if args.phone_stream_probe:
            from stage_phone_stream_loader import stage as phone_stream_stage
            m['phone_stream_stage'] = phone_stream_stage(ws, enter_xnu=args.phone_stream_xnu)
        if args.phone_loader_diagnostic:
            from stage_carrier_phone_loader import stage as phone_stage
            m['phone_loader_stage']=phone_stage(ws,xnu8792=args.phone_boot_ram_experiment)
        if args.fresh_dxe_stack:
            from stage_carrier_fresh_stack import stage as fresh_stage
            m['fresh_stack_stage']=fresh_stage(ws)
        if args.fresh_carrier_context:
            from stage_carrier_fresh_context import stage as context_stage
            m['fresh_context_stage']=context_stage(ws)
        if args.retire_cpu_roots:
            from stage_carrier_cpu_roots import stage as cpu_roots_stage
            m['cpu_roots_stage']=cpu_roots_stage(ws)
        if args.phone_fresh_context_diagnostic:
            from stage_carrier_phone_context import stage as phone_context_stage
            m['phone_context_stage']=phone_context_stage(ws)
        if args.phone_carrier_dma_observation:
            from stage_carrier_phone_dma import stage as phone_dma_stage
            m["phone_dma_stage"]=phone_dma_stage(ws)
        if args.phone_psci_observation:
            from stage_carrier_phone_psci import stage as phone_psci_stage
            m["phone_psci_stage"]=phone_psci_stage(ws)
        if args.phone_lifecycle_observation:
            from stage_carrier_phone_lifecycle import stage as phone_lifecycle_stage
            m["phone_lifecycle_stage"]=phone_lifecycle_stage(ws)
        if args.phone_boot_ram_experiment:
            from stage_carrier_phone_boot_ram import stage as phone_ram_stage
            m['phone_boot_ram_stage']=phone_ram_stage(ws)
        if args.qemu_carrier_ram_test:
            from stage_carrier_model_ram_test import stage as model_test_stage
            m['model_ram_test_stage']=model_test_stage(ws)
        if args.qemu_carrier_handoff:
            from stage_carrier_handoff import stage_abi,stage_services
            m['carrier_abi_stage']=stage_abi(ws)
            m['carrier_services_stage']=stage_services(ws)
        if args.qemu_carrier_head_release:
            from stage_carrier_model_head import stage as head_stage
            m['model_head_stage']=head_stage(ws,xnu8792=args.qemu_carrier_handoff)
        if args.load_witness:
            if args.direct_witness_reader:
                from stage_direct_carrier_witness import stage as witness_stage
            elif args.cached_witness_reader:
                from stage_cached_carrier_witness import stage as witness_stage
            elif args.compact_load_witness:
                from stage_compact_carrier_witness import stage as witness_stage
            else:
                from stage_carrier_load_witness import stage as witness_stage
            m['load_witness_stage']=witness_stage(ws)
        # The former generated binding must not survive in the source ledger.
        generated = ws / PKG / 'Sec/NativeImageBoundGenerated.h'
        assert generated.is_file()
        m['replaced_generated_header_sha256'] = sha(generated)
        for _rel in (
            'Platforms/OPPO/pbam00Pkg/Sec/CarrierFreshContextSec.c',
            'Platforms/OPPO/pbam00Pkg/Sec/CarrierSparseEntrySec.c',
            'Platforms/OPPO/pbam00Pkg/Sec/CarrierSparseReadSec.c',
            'Platforms/OPPO/pbam00Pkg/Library/MemoryMapLib/SparseCarrierPayload.c',
        ):
            _fp = ws / _rel
            if _fp.is_file():
                _fp.write_text(_fp.read_text().replace('!=SIZE_16MB', '>64ULL*SIZE_1MB').replace('0x2f4c000', '0x1f80000').replace('0x12fcc000', '0x12000000'))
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
                     *(['stage_retired_sec_entry.py'] if args.retire_entry else []), 'stage_carrier_image_profile.py', 'build_carrier_image_chain.py', 'phone_context_profile.py', *(['stage_stream_kernel_experiment.py'] if args.stream_kernel_experiment else []), *(['stage_carrier_phone_loader.py'] if args.phone_loader_diagnostic else []), *(['stage_carrier_phone_context.py'] if args.phone_fresh_context_diagnostic else []), *(['stage_carrier_phone_dma.py'] if args.phone_carrier_dma_observation else []), *(['stage_carrier_phone_psci.py'] if args.phone_psci_observation else []), *(['stage_carrier_phone_lifecycle.py'] if args.phone_lifecycle_observation else []), *(['stage_carrier_phone_boot_ram.py','stage_phone_boot_ram_timer.py','stage_xnu8792_boot_abi.py'] if args.phone_boot_ram_experiment else []), *(['stage_carrier_load_witness.py','carrier_load_witness.py'] if args.load_witness else []), *(['stage_compact_carrier_witness.py','carrier_load_witness_compact.py'] if args.compact_load_witness else []), *(['stage_cached_carrier_witness.py'] if args.cached_witness_reader else []), *(['stage_direct_carrier_witness.py'] if args.direct_witness_reader else []), *(['stage_carrier_fresh_stack.py'] if args.fresh_dxe_stack else []), *(['stage_carrier_fresh_context.py'] if args.fresh_carrier_context else []), *(['stage_carrier_cpu_roots.py'] if args.retire_cpu_roots else []), *(['stage_carrier_model_ram_test.py'] if args.qemu_carrier_ram_test else []), *(['stage_carrier_model_head.py'] if args.qemu_carrier_head_release else []), *(['stage_carrier_handoff.py','stage_xnu8792_boot_abi.py'] if args.qemu_carrier_handoff else []), *(['stage_carrier_ramdisk_profile.py'] if args.sparse_ramdisk else [])):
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
        m['model_reclaim_compiled']=args.qemu_carrier_ram_test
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
            header, binding = generate(ledger, nonce, span, 'expanded-carrier-v2-guard-epoch-fresh-full-fd-v1' + ('-retired-entry-v1' if args.retire_entry else '') + ('-fresh-dxe-stack-v1' if args.fresh_dxe_stack else '') + ('-fresh-carrier-context-v1' if args.fresh_carrier_context else '') + ('-retire-cpu-roots-v1' if args.retire_cpu_roots else '') + ('-direct-compact-witness-v2' if args.direct_witness_reader else '-cached-compact-witness-v2' if args.cached_witness_reader else '-compact-load-witness-v2' if args.compact_load_witness else '-load-witness-v1' if args.load_witness else ''))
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
            shimcmd = [a.replace('NativeImageSource.c','CarrierImageSource.c').replace('NativeImageHandoff.c','CarrierImageHandoff.c').replace('-DPBAM_NATIVE_IMAGE_SOURCE','-DPBAM_CARRIER_IMAGE_SOURCE') for a in shimcmd]
            shimcmd += ['-DPBAM_EXPANDED_CARRIER', '-DPBAM_GUARD_EPOCH', *m['stage']['shim_sources']]
            if args.uefi_arena_64m: shimcmd += ['-DPBAM_UEFI_ARENA_64M']
            if args.load_witness:shimcmd += ['-DPBAM_CARRIER_LOAD_WITNESS', *m['load_witness_stage']['source_units']]
            if args.compact_load_witness:shimcmd += ['-DPBAM_CARRIER_LOAD_WITNESS_COMPACT']
            if args.direct_witness_reader:shimcmd += ['-DPBAM_WITNESS_DIRECT_READER']
            if args.cached_witness_reader:shimcmd += ['-DPBAM_WITNESS_CACHED_READER']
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
        assert secmain.index('<PbamReserveBoundCarrierImage>') < secmain.index('<PbamConsumeGuardEpoch>') < secmain.index('<PbamEnableMmu>')
        if args.retire_cpu_roots:
            # Never accept staging text as proof that EDK included the block.
            from audit_boot_carrier_native import instructions
            roots=sec.split('<PbamCarrierCpuRootsBegin>:',1)[1].split('<PbamCarrierCpuRootsReady>:',1)[0]
            root_ops=instructions(roots)
            writers=[arg.split(',')[0].strip().lower() for op,arg in root_ops if op=='msr']
            assert writers==['sp_el0','tpidrro_el0','tpidr_el1','elr_el1','spsr_el1'],writers
            assert all(op not in {'smc','hvc','dc','ic','tlbi','at','sys','sysl','bl','blr','eret'} and not op.startswith('st') for op,arg in root_ops)
            assert len(edges(body(sec,'PbamContinueCarrierFromFreshStack'),'PbamCheckCarrierCpuRoots'))==1
            m['cpu_roots_machine_code_verified']=True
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
                 scope='expanded v2 source observer in Shim and actual SEC reservation caller; fresh full FD and Shim bound together; no payload reclaim or boot execution/ownership proof')
    except Exception:
        m['error'] = traceback.format_exc()
    (d / 'manifest.json').write_text(json.dumps(m, indent=2) + '\n')
    report = '[WSL expanded carrier v2 full Mu FD + Shim fresh chain / non-phone] ' + ('retired SEC entry / ' if args.retire_entry else '') + 'guard epoch binding/span convergence - '
    report += ('PASS_OFFLINE_CHAIN' if m['passed'] else 'FAIL')
    report += '; evidence ' + str(d.relative_to(ROOT)) + '; no Android boot, device access, RAM reclaim, guard runtime or XNU proof.'
    subprocess.run([sys.executable, ROOT / 'UniXNU-pbam00/scripts/report.py', report], check=True, cwd=ROOT)
    print(json.dumps({k: v for k, v in m.items() if k not in ('source_sha256', 'protected_source_sha256', 'commands', 'artifact_sha256')}, indent=2))
    print('EVIDENCE', d.relative_to(ROOT))
    return 0 if m['passed'] else 1

if __name__ == '__main__':
    raise SystemExit(main())
