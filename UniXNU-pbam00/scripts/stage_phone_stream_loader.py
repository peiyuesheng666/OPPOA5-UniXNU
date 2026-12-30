"""Isolated DEBUG phone 64MiB streaming-loader probe.

Composes the pinned upstream DarwinBoot.c with:
  1. stage_stream_kernel_experiment (PBAM_STREAM_KERNEL_EXPERIMENT)
  2. stage_xnu8792_boot_abi local CommandLine capacity fix + Xnu8792BootArgs.h
  3. CarrierPhoneLoaderDxe + PhoneJournalBudget.h (50-line append-only journal)
  4. AllocateSpan metrics (GetMap size, max conventional run, start, attempts)
  5. Bounded stop immediately after PbamStreamKernelSegments (before EBS/XNU)

Never modifies refs/ or existing non-streaming phone profiles.
"""
from pathlib import Path
import hashlib
import importlib.util
import os
import shutil
import struct
import subprocess
import zlib
from stage_guard_epoch_profile import ROOT, PKG
from stage_carrier_phone_loader import budget_journal


def build_phone_xnu_adt_header(dest_path, *, resource_fdt=None):
    """Build PBAM00 XNU-8792 boot ADT (real SDM450 GIC/timer + random-seed/NVRAM/cpus)."""
    spec = importlib.util.spec_from_file_location('pbam_adt', ROOT / 'UniXNU-pbam00/dts/xnu8792/build_adt.py')
    adt = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(adt)
    fdt = ROOT / 'UniXNU-pbam00/reports/evidence/a5-live-fdt.dtb'
    w, q, node, words = adt.word, adt.wide, adt.node, adt.words
    # Validate real PBAM00 board/peripherals via build_adt first.
    _ = adt.build(fdt)
    gic = '/soc/interrupt-controller@b000000'
    timer = '/soc/timer@b120000'
    base, ds, cpu, cs = adt.cells(fdt, gic, 'reg')
    t, ts = adt.cells(fdt, timer, 'reg')
    (hz,) = adt.cells(fdt, '/soc/timer', 'clock-frequency')
    ppis = adt.cells(fdt, '/soc/timer', 'interrupts')
    # Synthetic blank CHRP NVRAM bank (8192 B), matching xnu_replay.blank_bank().
    def hdr(kind, sz, label):
        h = bytearray(struct.pack('<BBH12s', kind, 0, sz // 16, label))
        h[1] = (sum(h) - 1) % 255 + 1
        return h
    bank = bytearray(8192)
    bank[:16] = hdr(0x5a, 32, b'nvram')
    bank[32:48] = hdr(0x70, len(bank) - 32, b'common')
    bank[20:24] = w(1)
    bank[16:20] = w(zlib.adler32(bank[20:]))
    dim = {'#address-cells': w(2), '#size-cells': w(2)}
    dram_base, dram_size = adt.fdt_dram_geometry(fdt)
    chosen = {
        'psci-method': 'smc',
        'darwin-board': 'pbam00',
        'dram-base': q(dram_base),
        'dram-size': q(dram_size),
        'darwinboot-memory-excluded': bytes(128),
        'random-seed': os.urandom(256),
        'crypto-hash-method': 'sha2-384',
        'certificate-production-status': w(0),
        'effective-production-status-ap': w(0),
        'certificate-security-mode': w(1),
        'effective-security-mode-sep': w(1),
        'mix-n-match-prevention-status': w(0),
        'chip-id': w(0x8015),
        'board-id': w(0x06),
        'chip-epoch': w(1),
        'security-domain': w(1),
        'unique-chip-id': q(0x0000000012345678),
        'osenvironment': 'main',
        'amfi-only-platform-code': w(1),
        'ephemeral-storage': w(1),
        'display-scale': w(2),
        'display-rotation': w(0),
        'boot-manifest-hash': hashlib.sha384(b'PBAM00.OwnerBootSet.v1\x00' + bytes.fromhex('a86e118220ccf3d872f45d7aec000be098692325b6e0fd1fb10340bb0907be58') + bytes.fromhex('2b8e54ac372d168b526425e748e855f79aeed6bbd5c219fef693473d214a7c0d')).digest(),
        'nvram-bank-size': w(8192),
        'nvram-bank-count': w(1),
        'nvram-current-bank': w(0),
        'nvram-proxy-data': bytes(bank),
        'root-matching': '<dict><key>IOProviderClass</key><string>IOMedia</string><key>IOPropertyMatch</key><dict><key>UUID</key><string>C0E57B4D-A9D7-4E52-A535-EA8C49357BDE</string></dict></dict>',
    }
    raw = node(
        'device-tree',
        dict(dim, model='iPhone10,6', compatible='qcom,sdm450', **{'platform-name': 'pbam00', 'target-type': 'D221'}),
        node('chosen', chosen, node('memory-map', {}), node('manifest-properties', {'BNCH': hashlib.sha256(b'PBAM00.OwnerBootSet.v1\x00' + bytes.fromhex('a86e118220ccf3d872f45d7aec000be098692325b6e0fd1fb10340bb0907be58') + bytes.fromhex('2b8e54ac372d168b526425e748e855f79aeed6bbd5c219fef693473d214a7c0d')).digest()}), node('machine-timeouts', {'global-scale': w(20)})),
        node('defaults', {'kern.vm_compressor': w(2)}),
        node(
            'product',
            {
                'product-name': 'iPhone X',
                'product-description': 'iPhone X',
                'artwork-device-idiom': 'phone',
                'artwork-device-subtype': w(2436),
                'artwork-scale-factor': w(2),
                'artwork-display-gamut': 'P3',
                'compatible-device-fallback': 'iPhone10,6',
                'thin-bezel': w(1),
                'display-corner-radius': w(39),
            },
        ),
        node(
            'buttons',
            {
                'compatible': 'buttons',
                'device_type': 'buttons',
                'button-names': b'hold\x00voldown\x00volup\x00',
                'home-button-type': w(2),
            },
        ),
        node('options', {}),
        node(
            'cpus',
            {},
            node(
                'cpu0',
                {
                    'device_type': 'cpu',
                    'reg': w(0),
                    'cpu-id': w(0),
                    'state': 'running',
                    'timebase-frequency': w(hz),
                    'fixed-frequency': w(hz),
                    'clock-frequency': w(1800000000),
                    'bus-frequency': w(100000000),
                    'memory-frequency': w(100000000),
                    'peripheral-frequency': w(24000000),
                },
            ),
        ),
        node('arch-timer-evidence', {'fdt-ppi-cells': words(*ppis)}),
        node(
            'arm-io',
            dict(dim, device_type='sdm450', ranges=q(0, base, t + ts - base)),
            node('gic', {'device_type': 'interrupt-controller', 'interrupt-controller': 'master', 'compatible': 'qcom,msm-qgic2', 'reg': q(0, ds, cpu - base, cs)}),
            node('timer', {'device_type': 'timer', 'compatible': 'arm,armv7-timer-mem', 'reg': q(t - base, ts)}),
        ),
    )
    blob = adt.align_wide_properties(raw)
    if resource_fdt is not None:
        # The embedded tree replaces the FAT ADT. Append board metadata here,
        # preserving every existing boot property and its wide-value alignment.
        resource_fdt = Path(resource_fdt)
        source = resource_fdt.read_bytes()
        spec = importlib.util.spec_from_file_location(
            'pbam_smem_adt', ROOT / 'scripts/pbam00/patch_smem_adt.py')
        resources = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(resources)
        def get(path, key, kind):
            values = subprocess.check_output(
                ['fdtget', '-d', '', '-t' + kind, str(resource_fdt), path, key],
                text=True).split()
            return values if kind == 's' else [int(v, 16) for v in values]
        resources.resource_properties(get)
        if resource_fdt.read_bytes() != source:
            raise ValueError('resource FDT changed during validation')
        blob = resources.patch(blob, hashlib.sha256(source).digest())
    lines = ['#pragma once', f'STATIC CONST UINT8 mPbamPhoneAdt[{len(blob)}] = {{']
    for off in range(0, len(blob), 16):
        lines.append('  ' + ','.join(f'0x{b:02x}' for b in blob[off:off + 16]) + ',')
    lines.append('};')
    dest_path.write_text('\n'.join(lines) + '\n')
    return len(blob)


def span_metrics(text):
    start = text.index('AllocateSpan (KERNEL *Kernel, UINT64 WindowSize, UINT64 WindowFloor, UINT64 HeadSize, EFI_PHYSICAL_ADDRESS *Address)')
    end = text.index('// The image behind the kernel:', start)
    body = text[start:end]
    decl = '  UINT64                SkipAddress;'
    assert body.count(decl) == 1
    body = body.replace(
        decl,
        decl
        + '\n  UINTN                 PhoneAllocationAttempts = 0;'
        + '\n  UINT64                PhoneBestBytes = 0;'
        + '\n  UINT64                PhoneBestStart = 0;',
    )
    mark = '  Status = GetMap (&Map, &Capacity, &Size, &Key, &Stride);'
    assert body.count(mark) == 1
    scan = (
        '\n  PhoneLoaderEvent(27,Status,EFI_ERROR(Status)?0:Size);'
        '\n  if (!EFI_ERROR (Status)) {'
        '\n    UINTN Off; UINT64 RunStart = 0, RunBytes = 0;'
        '\n    for (Off = 0; Off + Stride <= Size; Off += Stride) {'
        '\n      EFI_MEMORY_DESCRIPTOR *D = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)Map + Off);'
        '\n      if (D->Type == EfiConventionalMemory) {'
        '\n        UINT64 S = D->PhysicalStart, B = D->NumberOfPages * EFI_PAGE_SIZE;'
        '\n        if (RunBytes != 0 && RunStart + RunBytes == S) { RunBytes += B; }'
        '\n        else { RunStart = S; RunBytes = B; }'
        '\n        if (RunBytes > PhoneBestBytes) { PhoneBestBytes = RunBytes; PhoneBestStart = RunStart; }'
        '\n      }'
        '\n    }'
        '\n  }'
    )
    body = body.replace(mark, mark + scan)
    mark = '    Status = gBS->AllocatePages (AllocateAddress, EfiLoaderCode, EFI_SIZE_TO_PAGES (HeadSize), &Candidate);'
    assert body.count(mark) == 1
    body = body.replace(mark, '    PhoneAllocationAttempts++;\n' + mark)
    mark = '  FreePool (Map);\n  return Status;'
    assert body.count(mark) == 1
    body = body.replace(
        mark,
        '  PhoneLoaderEvent(28,EFI_SUCCESS,(UINTN)PhoneBestBytes);\n'
        '  PhoneLoaderEvent(29,EFI_SUCCESS,(UINTN)PhoneBestStart);\n'
        '  PhoneLoaderEvent(30,EFI_SUCCESS,PhoneAllocationAttempts);\n'
        + mark,
    )
    return text[:start] + body + text[end:]


def stage(ws, *, enter_xnu=False):
    ws = Path(ws).resolve()
    assert ws.is_relative_to(Path('/root/pbam00-build'))
    pkg = ws / PKG
    # Caller must have already staged stage_stream_kernel_experiment on pinned DarwinBoot.
    target = ws / 'DarwinBootPkg/Driver/DarwinBoot.c'
    inf = ws / 'DarwinBootPkg/Driver/DarwinBoot.inf'
    assert (ws / 'stream-kernel-stage.json').is_file(), 'stage_stream_kernel_experiment must run first'

    # v75: Surgical progress probes ONLY for segments >= 11 (uses <= 8 journal
    # lines, leaving 14+ lines free for EBS, DarwinEnter, XNU and EL0-SC).
    # PhoneLoaderJournal.h is also patched non-fatal so journal can never hang.
    stream_h = ws / 'DarwinBootPkg/Driver/CarrierStreamKernel.h'
    sh = stream_h.read_text()
    # v81: Keep 4MB chunk optimization, remove 6 timing lines so XNU gets full journal tail!
    sh = sh.replace('#define PBAM_STREAM_CHUNK       SIZE_64KB', '#define PBAM_STREAM_CHUNK       SIZE_4MB', 1)
    stream_h.write_text(sh)

    # v94: Upgrade staged UniXNURamDiskDxe from 1-slot to 8-slot chunk cache (8 MiB).
    # Slot 0 stays pinned to chunk 0 (FAT table) to eliminate FAT<->data TianoDecompress thrashing!
    rd_c = ws / 'UniXNUPkg/Driver/UniXNURamDiskDxe/UniXNURamDiskDxe.c'
    if rd_c.is_file():
        rt = rd_c.read_text()
        assert 'STATIC UINT32                   mCachedChunk = MAX_UINT32;' in rt, 'UniXNURamDiskDxe cache anchor missing'
        rt = rt.replace(
            'STATIC UINT8                    *mChunkCache;\n',
            '#define PBAM_CACHE_SLOTS 8\nSTATIC UINT8                    *mChunkCache;\nSTATIC UINT8                    *mChunkSlots[PBAM_CACHE_SLOTS];\nSTATIC UINT32                   mCachedChunks[PBAM_CACHE_SLOTS];\n',
            1,
        )
        rt = rt.replace(
            '  if (Index == mCachedChunk) {\n    return EFI_SUCCESS;\n  }',
            '  UINT32 Slot = (Index == 0) ? 0u : (1u + (Index % (PBAM_CACHE_SLOTS - 1u)));\n'
            '  if (mChunkSlots[Slot] == NULL) {\n'
            '    mChunkSlots[Slot] = AllocatePool (PACKED_CHUNK_SIZE);\n'
            '    if (mChunkSlots[Slot] == NULL) { return EFI_OUT_OF_RESOURCES; }\n'
            '    mCachedChunks[Slot] = MAX_UINT32;\n'
            '  }\n'
            '  mChunkCache = mChunkSlots[Slot];\n'
            '  if (Index == mCachedChunks[Slot]) {\n    return EFI_SUCCESS;\n  }',
            1,
        )
        rt = rt.replace('    mCachedChunk = Index;', '    mCachedChunks[Slot] = Index; mCachedChunk = Index;', 1)
        rt = rt.replace(
            '    mChunkCache = AllocatePool (PACKED_CHUNK_SIZE);',
            '    for (UINT32 _si = 0; _si < PBAM_CACHE_SLOTS; _si++) { mChunkSlots[_si] = NULL; mCachedChunks[_si] = MAX_UINT32; }\n'
            '    mChunkSlots[0] = AllocatePool (PACKED_CHUNK_SIZE);\n'
            '    mChunkCache = mChunkSlots[0];',
            1,
        )
        rd_c.write_text(rt)

    # Replace offline CarrierFatProbeDxe with phone-only bounded CarrierPhoneLoaderDxe.
    shutil.copytree(ROOT / 'uefi-pbam00' / PKG / 'Tests/CarrierPhoneLoaderDxe', pkg / 'Tests/CarrierPhoneLoaderDxe')
    old = PKG + '/Tests/CarrierFatProbeDxe/CarrierFatProbeDxe.inf'
    new = PKG + '/Tests/CarrierPhoneLoaderDxe/CarrierPhoneLoaderDxe.inf'
    for name in ('Board.dsc', 'BoardSec.fdf'):
        p = pkg / name
        t = p.read_text()
        assert old in t, name
        p.write_text(t.replace(old, new))
    journal = pkg / 'Sec/DebugPstoreJournal.h'
    journal.write_text(budget_journal(journal.read_text(), pkg / 'Tests/CarrierPhoneLoaderDxe/PhoneJournalBudget.h'))
    shutil.rmtree(pkg / 'Tests/CarrierFatProbeDxe')

    # Apply XNU 8792 local CommandLine buffer capacity fix + forced header.
    # Also make staged PhoneLoaderJournal.h non-fatal when journal is full.
    pj_h = pkg / 'Tests/CarrierPhoneLoaderDxe/PhoneLoaderJournal.h'
    pj_t = pj_h.read_text()
    pj_t = pj_t.replace(
        'if(!journal_append((volatile unsigned *)(UINTN)Slot,4096,(CONST volatile unsigned char *)Record))CpuDeadLoop();',
        '(void)journal_append((volatile unsigned *)(UINTN)Slot,4096,(CONST volatile unsigned char *)Record); /* v74: never hang when journal full */',
    )
    pj_h.write_text(pj_t)
    header = ROOT / 'uefi-pbam00' / PKG / 'Drivers/HandoffDxe/Xnu8792BootArgs.h'
    shutil.copy2(header, target.parent / header.name)
    t = target.read_text()
    old_cmd = 'CHAR8                           CommandLine[1024];'
    new_cmd = 'CHAR8                           CommandLine[sizeof (((DARWIN_BOOT_ARGS *)0)->CommandLine)];'
    assert t.count(old_cmd) == 1, 'CommandLine[1024] anchor missing'
    t = t.replace(old_cmd, new_cmd, 1)

    include = '#include <Uefi.h>'
    assert t.count(include) == 1
    t = t.replace(include, include + '\n#include "' + str(pkg / 'Tests/CarrierPhoneLoaderDxe/PhoneLoaderJournal.h') + '"', 1)

    hooks = [
        ('  Status = PbamOpenStreamKernel (Root, Request->KernelPath, &StreamKernel, &ImageSize, &Kernel);', 20, '(UINTN)({ UINT64 _t; __asm__ volatile("mrs %0, cntpct_el0":"=r"(_t)); _t/19200ULL; })'),
        ('    Status = AllocateWindow (&Kernel, WindowSize, &Address);', 24, '(UINTN)({ UINT64 _t; __asm__ volatile("mrs %0, cntpct_el0":"=r"(_t)); _t/19200ULL; })'),
        ('    Status = AllocateSpan (&Kernel, WindowSize, WindowFloor, HeadSize, &Address);', 25, '(UINTN)({ UINT64 _t; __asm__ volatile("mrs %0, cntpct_el0":"=r"(_t)); _t/19200ULL; })'),
        ('  Status = PbamStreamKernelSegments (StreamKernel, ImageSize, &Kernel, Address, (UINTN)Used);', 21, '(UINTN)({ UINT64 _t; __asm__ volatile("mrs %0, cntpct_el0":"=r"(_t)); _t/19200ULL; })'),
    ]
    for mark, phase, expr in hooks:
        assert t.count(mark) >= 1, mark
        t = t.replace(mark, mark + f'\n  PhoneLoaderEvent({phase},Status,{expr});')

    # Either stop cleanly right after segment copy (default pre-EBS probe), OR
    # continue through real ExitBootServices and DarwinEnter into XNU.
    seg_mark = '  Status = PbamStreamKernelSegments (StreamKernel, ImageSize, &Kernel, Address, (UINTN)Used);\n  PhoneLoaderEvent(21,Status,(UINTN)({ UINT64 _t; __asm__ volatile("mrs %0, cntpct_el0":"=r"(_t)); _t/19200ULL; }));\n  if (EFI_ERROR (Status)) { goto Fail; }'
    assert t.count(seg_mark) == 1, 'stream segment hook anchor missing'
    if not enter_xnu:
        t = t.replace(
            seg_mark,
            seg_mark + '\n  PhoneLoaderEvent(26,EFI_SUCCESS,(UINTN)Allocated);\n  Status=EFI_ABORTED;goto Fail; /* diagnostic stops after segment copy, before EBS/XNU */',
            1,
        )
    else:
        # Install minimal honest TimerArch (SetTimerPeriod(0) masks CNTV_CTL_EL0)
        # and CpuArch (DisableInterrupt masks IRQ via DAIFSet) in CarrierPhoneLoaderDxe
        # so CoreExitBootServices can complete cleanly without triggering the
        # early PeriodicCpuDxe/Ppi20TimerDxe APRIORI hang seen in nonce=1412696322.
        probe_dir = pkg / 'Tests/CarrierPhoneLoaderDxe'
        arch_hdr = probe_dir / 'PhoneEbsArch.h'
        arch_hdr.write_text(
            '#pragma once\n'
            '#include <Protocol/Cpu.h>\n'
            '#include <Protocol/Timer.h>\n'
            'STATIC EFI_STATUS EFIAPI PbMinSetTimerPeriod(EFI_TIMER_ARCH_PROTOCOL *This, UINT64 Period) {\n'
            '  (VOID)This;\n'
            '  if (Period != 0) return EFI_UNSUPPORTED;\n'
            '  __asm__ volatile("msr cntv_ctl_el0, %0\\n isb" :: "r"(2ULL) : "memory");\n'
            '  return EFI_SUCCESS;\n'
            '}\n'
            'STATIC EFI_STATUS EFIAPI PbMinGetTimerPeriod(EFI_TIMER_ARCH_PROTOCOL *This, UINT64 *Period) {\n'
            '  (VOID)This; if (!Period) return EFI_INVALID_PARAMETER; *Period = 0; return EFI_SUCCESS;\n'
            '}\n'
            'STATIC EFI_STATUS EFIAPI PbMinGenSoftInt(EFI_TIMER_ARCH_PROTOCOL *This) { (VOID)This; return EFI_UNSUPPORTED; }\n'
            'STATIC EFI_STATUS EFIAPI PbMinRegTimerHandler(EFI_TIMER_ARCH_PROTOCOL *This, EFI_TIMER_NOTIFY Notify) {\n'
            '  (VOID)This; return Notify ? EFI_UNSUPPORTED : EFI_SUCCESS;\n'
            '}\n'
            'STATIC EFI_STATUS EFIAPI PbMinDisableIrq(EFI_CPU_ARCH_PROTOCOL *This) {\n'
            '  (VOID)This;\n'
            '  __asm__ volatile("msr daifset, #2\\n isb" ::: "memory");\n'
            '  return EFI_SUCCESS;\n'
            '}\n'
            'STATIC EFI_STATUS EFIAPI PbMinEnableIrq(EFI_CPU_ARCH_PROTOCOL *This) { (VOID)This; return EFI_UNSUPPORTED; }\n'
            'STATIC EFI_STATUS EFIAPI PbMinGetIrqState(EFI_CPU_ARCH_PROTOCOL *This, BOOLEAN *State) {\n'
            '  (VOID)This; if (!State) return EFI_INVALID_PARAMETER;\n'
            '  UINT64 Daif; __asm__ volatile("mrs %0, daif" : "=r"(Daif)); *State = ((Daif & 0x80ULL) == 0); return EFI_SUCCESS;\n'
            '}\n'
            'STATIC EFI_STATUS EFIAPI PbMinFlushCache(EFI_CPU_ARCH_PROTOCOL *This, EFI_PHYSICAL_ADDRESS S, UINT64 L, EFI_CPU_FLUSH_TYPE T) {\n'
            '  (VOID)This;(VOID)S;(VOID)L;(VOID)T; return EFI_SUCCESS;\n'
            '}\n'
            'STATIC EFI_STATUS EFIAPI PbMinNoOp(VOID) { return EFI_UNSUPPORTED; }\n'
            'STATIC EFI_TIMER_ARCH_PROTOCOL mPbMinTimer = {\n'
            '  PbMinRegTimerHandler, PbMinSetTimerPeriod, PbMinGetTimerPeriod, PbMinGenSoftInt\n'
            '};\n'
            'STATIC EFI_CPU_ARCH_PROTOCOL mPbMinCpu = {\n'
            '  PbMinFlushCache, PbMinEnableIrq, PbMinDisableIrq, PbMinGetIrqState,\n'
            '  (EFI_CPU_INIT)PbMinNoOp, (EFI_CPU_REGISTER_INTERRUPT_HANDLER)PbMinNoOp,\n'
            '  (EFI_CPU_GET_TIMER_VALUE)PbMinNoOp, (EFI_CPU_SET_MEMORY_ATTRIBUTES)PbMinNoOp,\n'
            '  1, 4\n'
            '};\n'
            'STATIC VOID PbEnsureEbsArch(EFI_HANDLE ImageHandle) {\n'
            '  VOID *Existing = NULL;\n'
            '  if (EFI_ERROR(gBS->LocateProtocol(&gEfiTimerArchProtocolGuid, NULL, &Existing))) {\n'
            '    gBS->InstallProtocolInterface(&ImageHandle, &gEfiTimerArchProtocolGuid, EFI_NATIVE_INTERFACE, &mPbMinTimer);\n'
            '  }\n'
            '  Existing = NULL;\n'
            '  if (EFI_ERROR(gBS->LocateProtocol(&gEfiCpuArchProtocolGuid, NULL, &Existing))) {\n'
            '    gBS->InstallProtocolInterface(&ImageHandle, &gEfiCpuArchProtocolGuid, EFI_NATIVE_INTERFACE, &mPbMinCpu);\n'
            '  }\n'
            '}\n'
        )
        probe_c = probe_dir / 'CarrierPhoneLoaderDxe.c'
        pc = probe_c.read_text()
        pc = pc.replace('#include "PhoneLoaderJournal.h"', '#include "PhoneLoaderJournal.h"\n#include "PhoneEbsArch.h"', 1)
        # Keep only phase 10 (Loader->Boot) in phone-stream-xnu so we have 8+
        # free journal lines for in-XNU arm_init/panic probes (phases 36..41).
        pc = pc.replace(
            'STATIC VOID Need(UINTN Phase,EFI_STATUS Status) {\n PhoneLoaderEvent(Phase,Status,0);\n if(EFI_ERROR(Status))CpuDeadLoop();\n}',
            'STATIC VOID Need(UINTN Phase,EFI_STATUS Status) {\n if(EFI_ERROR(Status)){PhoneLoaderEvent(Phase,Status,0);CpuDeadLoop();}\n}',
            1,
        )
        pc = pc.replace('Block->Media->LastBlock!=32767', 'Block->Media->LastBlock<32767', 1)
        pc = pc.replace(' PhoneLoaderEvent(1,EFI_SUCCESS,0);\n', '')
        pc = pc.replace(' PhoneLoaderEvent(5,EFI_SUCCESS,0x1000000);\n', '')
        pc = pc.replace(' PhoneLoaderEvent(12,EFI_SUCCESS,0); /* connection call boundary */\n', '')
        pc = pc.replace(' PhoneLoaderEvent(10,EFI_SUCCESS,0);', ' PbEnsureEbsArch(ImageHandle);\n PhoneLoaderEvent(10,EFI_SUCCESS,0);', 1)
        probe_c.write_text(pc)
        probe_inf = probe_dir / 'CarrierPhoneLoaderDxe.inf'
        pi = probe_inf.read_text()
        pi = pi.replace('  gUniXNULoaderProtocolGuid', '  gUniXNULoaderProtocolGuid\n  gEfiTimerArchProtocolGuid\n  gEfiCpuArchProtocolGuid', 1)
        probe_inf.write_text(pi)
        ebs_mark = '    Status = gBS->ExitBootServices (mImage, Key);'
        assert t.count(ebs_mark) == 1, 'ExitBootServices anchor missing'
        # v14: Embed PBAM00 XNU-8792 boot ADT (real SDM450 GIC/timer + random-seed/NVRAM/cpus)
        # and substitute it right after ReadFile(TreePath) before AdtNode validation.
        adt_hdr = target.parent / 'PbamPhoneAdt.h'
        build_phone_xnu_adt_header(adt_hdr, resource_fdt=os.environ.get('PBAM_PHONE_RESOURCE_FDT'))
        t = t.replace('#include <Uefi.h>', '#include <Uefi.h>\n#include "PbamPhoneAdt.h"', 1)
        tree_mark = '  Status = ReadFile (Root, TreePath, SIZE_16MB, &Tree, &TreeSize);\n  if (EFI_ERROR (Status)) { goto Fail; }'
        assert t.count(tree_mark) == 1, 'ReadFile TreePath anchor missing'
        t = t.replace(
            tree_mark,
            tree_mark + '\n'
            '  {\n'
            '    VOID *NewTree = AllocateCopyPool (sizeof (mPbamPhoneAdt), mPbamPhoneAdt);\n'
            '    if (NewTree != NULL) { FreePool (Tree); Tree = NewTree; TreeSize = sizeof (mPbamPhoneAdt); }\n'
            '  }',
            1,
        )
        t = t.replace(
            ebs_mark,
            '    /* v13/v22: Use clean "-v" boot-args and FB_TEXT_MODE (Video[1]=0) so\n'
            '     * XNU _PE_create_console passes kPETextScreen(2) to _initialize_screen\n'
            '     * and renders live Darwin verbose console text on the 720x1520 screen! */\n'
            '    Args->CommandLine[0] = \'-\'; Args->CommandLine[1] = \'v\'; Args->CommandLine[2] = \'\\0\';\n'
            '    Args->Video[1] = 0;\n'
            '    PhoneLoaderEvent(31,EFI_SUCCESS,(UINTN)({ UINT64 _t; __asm__ volatile("mrs %0, cntpct_el0":"=r"(_t)); _t/19200ULL; }));\n'
            + ebs_mark
            + '\n    PhoneLoaderEvent(32,Status,(UINTN)({ UINT64 _t; __asm__ volatile("mrs %0, cntpct_el0":"=r"(_t)); _t/19200ULL; }));',
            1,
        )
        enter_mark = '      DarwinEnter (ArgsAddress, Address + Kernel.Entry - Kernel.Base, Address, HeadSize, Video[0], Video[2] * Video[4]);'
        if t.count(enter_mark) != 1:
            # Find the actual Excluded != NULL DarwinEnter call verbatim.
            idx = t.index('DarwinEnter (', t.index('if (Excluded == NULL)'))
            end_idx = t.index(';', idx) + 1
            call_line = t[idx:end_idx]
            # The second DarwinEnter is for Excluded != NULL
            idx2 = t.index('DarwinEnter (', end_idx)
            end_idx2 = t.index(';', idx2) + 1
            enter_mark = t[idx2:end_idx2]
        assert t.count(enter_mark) == 1, 'Excluded DarwinEnter anchor missing'
        # Global buffers populated in C before DarwinEnter; Entry.S copies the
        # 80-byte line straight to physical pstore AFTER MMU/cache shutdown,
        # literally 1 instruction before `br x1` into XNU _start.
        prep_helper = (
            'CHAR8 mPbPostMmuLine[80] __attribute__((aligned(8)));\n'
            'UINT64 mPbPostMmuAddr __attribute__((aligned(8))) = 0;\n'
            'CHAR8 mPbXnuLine[80] __attribute__((aligned(8)));\n'
            'UINT64 mPbXnuAddr __attribute__((aligned(8))) = 0;\n'
            'UINT64 mPbXnuRet __attribute__((aligned(8))) = 0;\n'
            'UINT64 mPbMapAddr __attribute__((aligned(8))) = 0;\n'
            'UINT64 mPbMapVal __attribute__((aligned(8))) = 0;\n'
            'STATIC UINT8 mPbL2Raw[8192] __attribute__((aligned(16)));\n'
            'extern VOID PbXnuStartBreadcrumb(VOID);\n'
            'STATIC VOID PbEncodeLine(CHAR8 Out[80], CONST volatile unsigned *Log, UINTN Phase, EFI_STATUS Status, UINTN Value) {\n'
            '  STATIC CONST CHAR8 Hex[] = "0123456789abcdef";\n'
            '  STATIC CONST CHAR8 Pfx[] = "PBAM00-UEFI-V2 ";\n'
            '  unsigned Record[8];\n'
            '  for (unsigned K = 0; K < 8; K++) Record[K] = Log[K];\n'
            '  Record[2] = (UINT32)Status; Record[3] = (UINT32)((UINT64)Status >> 32);\n'
            '  Record[4] = (UINT32)Value;  Record[5] = 0xa5c00000u | (UINT32)Phase;\n'
            '  for (unsigned K = 0; K < 15; K++) Out[K] = Pfx[K];\n'
            '  CONST UINT8 *Bytes = (CONST UINT8 *)Record;\n'
            '  for (unsigned K = 0; K < 32; K++) {\n'
            '    Out[15 + K * 2]     = Hex[(Bytes[K] >> 4) & 0xf];\n'
            '    Out[15 + K * 2 + 1] = Hex[Bytes[K] & 0xf];\n'
            '  }\n'
            '  Out[79] = \'\\n\';\n'
            '}\n'
            'STATIC VOID PbPreparePostMmuBreadcrumb(UINTN Phase, EFI_STATUS Status, UINTN Value) {\n'
            '  volatile unsigned *Log = (volatile unsigned *)(UINTN)BOARD_LOG;\n'
            '  unsigned long long Slot = 0;\n'
            '  if (!journal_descriptor(Log, SEC_FV_BASE, SEC_TOP, &Slot)) return;\n'
            '  volatile unsigned char *Out = (volatile unsigned char *)(UINTN)(Slot + 12 + (sizeof(journal_envelope) - 1));\n'
            '  unsigned I;\n'
            '  for (I = 0; I < PBAM_JOURNAL_LINES; I++) {\n'
            '    if (journal_empty_line(Out + I * PBAM_JOURNAL_LINE_BYTES)) break;\n'
            '  }\n'
            '  if (I >= PBAM_JOURNAL_LINES) return;\n'
            '  PbEncodeLine(mPbPostMmuLine, Log, Phase, Status, Value);\n'
            '  mPbPostMmuAddr = (UINT64)(UINTN)(Out + I * PBAM_JOURNAL_LINE_BYTES);\n'
            '  DarwinFlush((UINT64)(UINTN)mPbPostMmuLine, sizeof(mPbPostMmuLine));\n'
            '  DarwinFlush((UINT64)(UINTN)&mPbPostMmuAddr, sizeof(mPbPostMmuAddr));\n'
            '  if (I + 1 < PBAM_JOURNAL_LINES) {\n'
            '    /* v122: ENTRY_OFF=0x3ff488, START_B4=0x40126c */\n'
            '    UINT64 KBase = (UINT64)(UINTN)(Value - 0x410488ULL);\n'
            '    UINT64 PatchAt = KBase + 0x41226cULL;\n'
            '    if (*(volatile UINT32 *)(UINTN)PatchAt == 0x14000001u) {\n'
            '      /* 16-byte absolute trampoline at KBase + 0x3ffe00 */\n'
            '      UINT64 TrampAt = KBase + 0x409670ULL;\n'
            '      UINT64 TargetFn = (UINT64)(UINTN)PbXnuStartBreadcrumb;\n'
            '      ((volatile UINT32 *)(UINTN)TrampAt)[0] = 0x58000050u; /* ldr x16, #8 */\n'
            '      ((volatile UINT32 *)(UINTN)TrampAt)[1] = 0xd61f0200u; /* br x16 */\n'
            '      ((volatile UINT32 *)(UINTN)TrampAt)[2] = (UINT32)(TargetFn & 0xffffffffu);\n'
            '      ((volatile UINT32 *)(UINTN)TrampAt)[3] = (UINT32)(TargetFn >> 32);\n'
            '      DarwinFlush(TrampAt, 16);\n'
            '      INT64 Delta = (INT64)TrampAt - (INT64)PatchAt;\n'
            '      if (Delta >= -0x08000000LL && Delta < 0x08000000LL && (Delta & 3) == 0) {\n'
            '        PbEncodeLine(mPbXnuLine, Log, 35, EFI_SUCCESS, (UINTN)PatchAt);\n'
            '        mPbXnuAddr = (UINT64)(UINTN)(Out + (I + 1) * PBAM_JOURNAL_LINE_BYTES);\n'
            '        mPbXnuRet = PatchAt + 4;\n'
            '        *(volatile UINT32 *)(UINTN)PatchAt = 0x14000000u | (((UINT32)(Delta >> 2)) & 0x03ffffffu);\n'
            '        DarwinFlush((UINT64)(UINTN)mPbXnuLine, sizeof(mPbXnuLine));\n'
            '        DarwinFlush((UINT64)(UINTN)&mPbXnuAddr, sizeof(mPbXnuAddr));\n'
            '        DarwinFlush((UINT64)(UINTN)&mPbXnuRet, sizeof(mPbXnuRet));\n'
            '        DarwinFlush(PatchAt, 4);\n'
            '        if (I + 9 < PBAM_JOURNAL_LINES) {\n'
            '          UINT64 Line42Phys = (UINT64)(UINTN)(Out + (I + 2) * PBAM_JOURNAL_LINE_BYTES);\n'
            '          volatile UINT64 *DSlot = (volatile UINT64 *)(UINTN)(KBase + 0xd84a00ULL);\n'
            '          DSlot[0] = Line42Phys;\n'
            '          DSlot[1] = Line42Phys & ~0xfffULL;\n'
            '          DSlot[2] = Line42Phys & 0xfffULL;\n'
            '          DSlot[3] = 0ULL;\n'
            '          DarwinFlush((UINT64)(UINTN)DSlot, 32);\n'
            '          /* Keep bootstrap TTBR0 pstore mapping alive past _arm_vm_init (NOP bl _set_mmu_ttb at 0x405e30). */\n'
            '          if (*(volatile UINT32 *)(UINTN)(KBase + 0x405e30ULL) == 0x94004551u) {\n'
            '            *(volatile UINT32 *)(UINTN)(KBase + 0x405e30ULL) = 0xd503201fu;\n'
            '            DarwinFlush(KBase + 0x405e30ULL, 4);\n'
            '          }\n'
            '          static const UINT32 Stub0[14] = { 0xf0004bc9u, 0x91280129u, 0xf940012au, 0xb400012au, 0x9100014au, 0x1000012bu, 0xd2800a0cu, 0x3840156du, 0x3800154du, 0xf100058cu, 0x54ffffa1u, 0xd5033f9fu, 0xd10603ffu, 0x140b8d80u };\n'
            '          static const UINT32 Stub1[14] = { 0xf0004bc9u, 0x91280129u, 0xf940012au, 0xb400012au, 0x9101414au, 0x1000012bu, 0xd2800a0cu, 0x3840156du, 0x3800154du, 0xf100058cu, 0x54ffffa1u, 0xd5033f9fu, 0xa9bf7bfdu, 0x14176cbcu };\n'
            '          static const UINT32 Stub2[14] = { 0xf0004bc9u, 0x91280129u, 0xf940012au, 0xb400012au, 0x9102814au, 0x1000012bu, 0xd2800a0cu, 0x3840156du, 0x3800154du, 0xf100058cu, 0x54ffffa1u, 0xd5033f9fu, 0xa9ba6ffcu, 0x14023ce0u };\n'
            '          static const UINT32 Stub3[14] = { 0xf0004bc9u, 0x91280129u, 0xf940012au, 0xb400012au, 0x9103c14au, 0x1000012bu, 0xd2800a0cu, 0x3840156du, 0x3800154du, 0xf100058cu, 0x54ffffa1u, 0xd5033f9fu, 0xa9ba6ffcu, 0x140c61d8u };\n'
            '          static const UINT32 StubP[40] = { 0xf0004bc9u, 0x91280129u, 0xf9400d2au, 0xb500006au, 0xf940012au, 0xb40003aau, 0x9105014au, 0x1000042bu, 0xd2800a0cu, 0x3840156du, 0x3800154du, 0xf100058cu, 0x54ffffa1u, 0x100002ebu, 0xd280016cu, 0x3840156du, 0x3800154du, 0xf100058cu, 0x54ffffa1u, 0xb40001c0u, 0xaa0003ebu, 0xd280088cu, 0x3840156du, 0x3400014du, 0x710081bfu, 0x54000083u, 0x7101f9bfu, 0x54000048u, 0x14000002u, 0x5280040du, 0x3800154du, 0xf100058cu, 0x54fffec1u, 0xd5033f9fu, 0xd10083ffu, 0x17f98fe0u, 0x2d554e58u, 0x494e4150u, 0x00203a43u, 0xd503201fu };\n'
            '          static const UINT32 StubE[106] = { 0xf0004bc9u, 0x91280129u, 0xf9400d2au, 0xb500006au, 0xf940012au, 0xb4000baau, 0x9107814au, 0xaa0a03efu, 0x10000b8bu, 0xd28000acu, 0x3840156du, 0x3800154du, 0xf100058cu, 0x54ffffa1u, 0xb40001c0u, 0xaa0003ebu, 0xd280094cu, 0x3840156du, 0x3400014du, 0x710081bfu, 0x54000083u, 0x7101f9bfu, 0x54000048u, 0x14000002u, 0x5280040du, 0x3800154du, 0xf100058cu, 0x54fffec1u, 0xb40008a1u, 0x910141eau, 0x300008efu, 0x52800a0du, 0x3800154du, 0x5280086du, 0x3800154du, 0x528007adu, 0x3800154du, 0xf940842bu, 0xd280078cu, 0x9acc256du, 0x92400dadu, 0x386d69eeu, 0x3800154eu, 0xf100118cu, 0x54ffff6au, 0x5280040du, 0x3800154du, 0x5280098du, 0x3800154du, 0x52800a4du, 0x3800154du, 0x528007adu, 0x3800154du, 0xf9407c2bu, 0xd280078cu, 0x9acc256du, 0x92400dadu, 0x386d69eeu, 0x3800154eu, 0xf100118cu, 0x54ffff6au, 0x5280040du, 0x3800154du, 0x528008cdu, 0x3800154du, 0x5280082du, 0x3800154du, 0x52800a4du, 0x3800154du, 0x528007adu, 0x3800154du, 0xf9408c2bu, 0xd280078cu, 0x9acc256du, 0x92400dadu, 0x386d69eeu, 0x3800154eu, 0xf100118cu, 0x54ffff6au, 0x5280040du, 0x3800154du, 0x528008adu, 0x3800154du, 0x52800a6du, 0x3800154du, 0x52800a4du, 0x3800154du, 0x528007adu, 0x3800154du, 0xb941202bu, 0xd280038cu, 0x9acc256du, 0x92400dadu, 0x386d69eeu, 0x3800154eu, 0xf100118cu, 0x54ffff6au, 0xd5033f9fu, 0xd10643ffu, 0x140009c2u, 0x3a435845u, 0x32313020u, 0x36353433u, 0x61393837u, 0x65646362u, 0x00000066u };\n'
            '          static const struct { UINT32 Phase; UINT32 PatchOff; UINT32 ExpectInsn; UINT32 StubOff; UINT32 IsCall; CONST UINT32 *Words; UINT32 Count; } SList[6] = {\n'
            '            { 41u, 0x26d398u, 0xd10083ffu, 0x409390u, 0u, StubP, 40u },\n'
            '            {  0u, 0x40bd20u, 0xd10643ffu, 0x409490u, 0u, StubE, 106u },\n'
            '            {  0u, 0u, 0u, 0u, 0u, NULL, 0u },\n'
            '            {  0u, 0u, 0u, 0u, 0u, NULL, 0u },\n'
            '            {  0u, 0u, 0u, 0u, 0u, NULL, 0u },\n'
            '            {  0u, 0u, 0u, 0u, 0u, NULL, 0u },\n'
            '          };\n'
            '          (VOID)Stub0; (VOID)Stub1; (VOID)Stub2; (VOID)Stub3;\n'
            '          for (unsigned P = 0; P < 2; P++) {\n'
            '            UINT64 PatchAt = KBase + SList[P].PatchOff;\n'
            '            UINT64 StubAt  = KBase + SList[P].StubOff;\n'
            '            if (*(volatile UINT32 *)(UINTN)PatchAt == SList[P].ExpectInsn) {\n'
            '              for (unsigned K = 0; K < SList[P].Count; K++) ((volatile UINT32 *)(UINTN)StubAt)[K] = SList[P].Words[K];\n'
            '              if (SList[P].Phase != 0u) {\n'
            '                CHAR8 LineP[80];\n'
            '                PbEncodeLine(LineP, Log, SList[P].Phase, EFI_SUCCESS, (UINTN)(0x07004000u + SList[P].PatchOff));\n'
            '                for (unsigned K = 0; K < 80; K++) ((volatile CHAR8 *)(UINTN)(StubAt + SList[P].Count * 4ULL))[K] = LineP[K];\n'
            '              }\n'
            '              UINT32 Op = SList[P].IsCall ? 0x94000000u : 0x14000000u;\n'
            '              *(volatile UINT32 *)(UINTN)PatchAt = Op | ((UINT32)(((INT64)SList[P].StubOff - (INT64)SList[P].PatchOff) >> 2) & 0x03ffffffu);\n'
            '              DarwinFlush(StubAt, SList[P].Count * 4ULL + (SList[P].Phase ? 80ULL : 0ULL));\n'
            '              DarwinFlush(PatchAt, 4);\n'
            '            }\n'
            '          }\n'
            '          {\n'
            '            /* Map the REAL runtime pstore slot (ramoops 0x914xxxxx on PBAM00) into TTBR0. */\n'
            '            UINT64 LineAddr = (UINT64)(UINTN)(Out + (I + 2) * PBAM_JOURNAL_LINE_BYTES);\n'
            '            UINT64 Block = LineAddr & ~0x1fffffULL;\n'
            '            UINT64 L1Idx = LineAddr >> 30;\n'
            '            UINT64 TableBase = KBase + 0x169000ULL;\n'
            '            if (L1Idx == 0) {\n'
            '              mPbMapAddr = TableBase + 0x2000ULL + ((LineAddr >> 21) & 511ULL) * 8ULL;\n'
            '              mPbMapVal = Block | 0x605ULL;\n'
            '            } else if (L1Idx < 256) {\n'
            '              UINT64 *L2 = (UINT64 *)(((UINTN)mPbL2Raw + 4095) & ~(UINTN)4095);\n'
            '              for (unsigned K = 0; K < 512; K++) L2[K] = 0;\n'
            '              L2[(LineAddr >> 21) & 511ULL] = Block | 0x605ULL;\n'
            '              DarwinFlush((UINT64)(UINTN)L2, 4096);\n'
            '              mPbMapAddr = TableBase + L1Idx * 8ULL;\n'
            '              mPbMapVal = (UINT64)(UINTN)L2 | 3ULL;\n'
            '            }\n'
            '            DarwinFlush((UINT64)(UINTN)&mPbMapAddr, 8);\n'
            '            DarwinFlush((UINT64)(UINTN)&mPbMapVal, 8);\n'
            '          }\n'
            '        }\n'
            '      }\n'
            '    }\n'
            '  }\n'
            '}\n'
        )
        t = t.replace('STATIC\nEFI_STATUS\nEFIAPI\nBoot (', prep_helper + '\nSTATIC\nEFI_STATUS\nEFIAPI\nBoot (', 1)
        t = t.replace(
            enter_mark,
            'PhoneLoaderEvent(33,EFI_SUCCESS,(UINTN)({ UINT64 _t; __asm__ volatile("mrs %0, cntpct_el0":"=r"(_t)); _t/19200ULL; }));\n'
            '      PbPreparePostMmuBreadcrumb(34,EFI_SUCCESS,(UINTN)(Address + Kernel.Entry - Kernel.Base));\n      '
            + enter_mark,
            1,
        )
        entry_s = ws / 'DarwinBootPkg/Driver/Entry.S'
        es = entry_s.read_text()
        tail_anchor = '  tlbi vmalle1\n  dsb sy\n  isb\n  br x1'
        assert es.count(tail_anchor) == 1, 'Entry.S br x1 anchor missing'
        post_mmu_asm = (
            '  tlbi vmalle1\n'
            '  dsb sy\n'
            '  isb\n'
            '  adrp x4, mPbPostMmuAddr\n'
            '  add  x4, x4, :lo12:mPbPostMmuAddr\n'
            '  ldr  x5, [x4]\n'
            '  cbz  x5, 9f\n'
            '  adrp x6, mPbPostMmuLine\n'
            '  add  x6, x6, :lo12:mPbPostMmuLine\n'
            '  mov  x7, #80\n'
            '8:\n'
            '  ldrb w8, [x6], #1\n'
            '  strb w8, [x5], #1\n'
            '  subs x7, x7, #1\n'
            '  b.ne 8b\n'
            '  dsb  sy\n'
            '9:\n'
            '  br x1\n\n'
            'ASM_FUNC(PbXnuStartBreadcrumb)\n'
            '  adrp x9, mPbXnuAddr\n'
            '  add  x9, x9, :lo12:mPbXnuAddr\n'
            '  ldr  x10, [x9]\n'
            '  cbz  x10, 10f\n'
            '  adrp x11, mPbXnuLine\n'
            '  add  x11, x11, :lo12:mPbXnuLine\n'
            '  mov  x12, #80\n'
            '11:\n'
            '  ldrb w13, [x11], #1\n'
            '  strb w13, [x10], #1\n'
            '  subs x12, x12, #1\n'
            '  b.ne 11b\n'
            '  dsb  sy\n'
            '10:\n'
            '  // Install the precomputed descriptor that maps the real pstore line\n'
            '  // (Normal Non-Cacheable, MAIR Attr1=0x44) into XNU bootstrap TTBR0.\n'
            '  adrp x9, mPbMapAddr\n'
            '  add  x9, x9, :lo12:mPbMapAddr\n'
            '  ldr  x9, [x9]\n'
            '  cbz  x9, 12f\n'
            '  adrp x10, mPbMapVal\n'
            '  add  x10, x10, :lo12:mPbMapVal\n'
            '  ldr  x10, [x10]\n'
            '  str  x10, [x9]\n'
            '  dsb  ish\n'
            '12:\n'
            '  adrp x9, mPbXnuRet\n'
            '  add  x9, x9, :lo12:mPbXnuRet\n'
            '  ldr  x10, [x9]\n'
            '  br   x10'
        )
        entry_s.write_text(es.replace(tail_anchor, post_mmu_asm, 1))
    t = span_metrics(t)
    target.write_text(t)

    # Combine all required flags into one [BuildOptions] section.
    inf_text = inf.read_text()
    marker = '\n[BuildOptions]\n  GCC:DEBUG_*_AARCH64_CC_FLAGS = -DPBAM_STREAM_KERNEL_EXPERIMENT\n'
    assert inf_text.count(marker) == 1, 'stream BuildOptions anchor missing'
    combined_flags = (
        '-DPBAM_STREAM_KERNEL_EXPERIMENT -DPBAM_PHONE_LOADER_DIAGNOSTIC -include '
        + str(target.parent / header.name)
    )
    inf_text = inf_text.replace(
        marker,
        '\n[BuildOptions]\n  GCC:DEBUG_GCCNOLTO_AARCH64_CC_FLAGS = ' + combined_flags + '\n',
        1,
    )
    inf.write_text(inf_text)

    return dict(
        phone_stream_probe=True,
        enter_xnu=bool(enter_xnu),
        xnu8792_header_sha256=hashlib.sha256(header.read_bytes()).hexdigest(),
        bounded_after_segment_copy=not enter_xnu,
        stops_before_ebs_and_xnu=not enter_xnu,
        whole_image_stays_reserved=True,
        source_ram_release=False,
        guard_modified=False,
        journal_policy='50 fixed append-only lines; omit 18 display/source snapshot tags; record AllocateSpan metrics, PbamStreamKernelSegments, and optional EBS/DarwinEnter',
    )
