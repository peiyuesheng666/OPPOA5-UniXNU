"""One-epoch AP/USB/SDCC/DBM read-only phone diagnostic; terminal in SEC."""
from pathlib import Path
from stage_guard_epoch_profile import ROOT,PKG
from stage_carrier_cpu_roots import sha

def stage(workspace):
    ws=Path(workspace).resolve()
    if ws==Path('/root/pbam00-build') or not ws.is_relative_to(Path('/root/pbam00-build')):
        raise ValueError('private disk build required')
    sec=ws/PKG/'Sec';context=sec/'CarrierFreshContextSec.c';inf=sec/'BoundImageSec.inf'
    text=context.read_text();cfg=inf.read_text()
    assert text.count(' PhoneLoaderEvent(32,EFI_SUCCESS,sizeof context);')==1
    for macro in ('PBAM_QEMU_CARRIER','PBAM_PHONE_CARRIER_DMA_OBSERVATION',
                  'PBAM_PHONE_PSCI_OBSERVATION','PBAM_PHONE_LIFECYCLE_OBSERVATION'):
        assert macro not in cfg
    files=[
        'Sec/CarrierPhoneLifecycleSec.c',
        'Library/MemoryMapLib/Dwc3ObservationMapping.c',
        'Library/MemoryMapLib/Dwc3ObservationMapping.h',
        'Library/MemoryMapLib/ReadOnlyDwc3Mu.h',
        'Library/MemoryMapLib/SdccLegacyObservationMapping.c',
        'Library/MemoryMapLib/SdccLegacyObservationMapping.h',
        'Library/MemoryMapLib/ReadOnlySdccLegacyMu.h',
        'Library/MemoryMapLib/UsbWrapperObservationMapping.c',
        'Library/MemoryMapLib/UsbWrapperObservationMapping.h',
        'Library/MemoryMapLib/ReadOnlyUsbWrapperMu.h']
    for rel in files:
        (ws/PKG/rel).write_bytes((ROOT/'uefi-pbam00'/PKG/rel).read_bytes())
    headers=['ReadOnlyCarrierDma.h','ReadOnlyDwc3.h','ReadOnlySdccLegacy.h',
             'ReadOnlyPsci.h','ReadOnlyUsbWrapper.h']
    for name in headers:
        (ws/'BootShim'/name).write_bytes((ROOT/'uefi-pbam00/BootShim'/name).read_bytes())
    anchor='STATIC CONST EFI_GUID EntryGuid='
    assert text.count(anchor)==1
    text=text.replace(anchor,
        '__attribute__((noreturn)) VOID PbamObservePhoneLifecycle(PbamFreshCarrierContext *Context);\n'+anchor)
    anchor=' LoadDxeCoreFromFv(NULL,0);'
    assert text.count(anchor)==1
    text=text.replace(anchor,
        ' PbamObservePhoneLifecycle(&context); /* terminal one-epoch lifecycle observation */\n'+anchor)
    cfg=cfg.replace('  CarrierCpuRoots.c',
        '  CarrierCpuRoots.c\n  CarrierPhoneLifecycleSec.c\n'
        '  ../Library/MemoryMapLib/Dwc3ObservationMapping.c\n'
        '  ../Library/MemoryMapLib/SdccLegacyObservationMapping.c\n'
        '  ../Library/MemoryMapLib/UsbWrapperObservationMapping.c')
    cfg=cfg.replace('-DPBAM_PHONE_LOADER_DIAGNOSTIC',
        '-DPBAM_PHONE_LOADER_DIAGNOSTIC -DPBAM_PHONE_LIFECYCLE_OBSERVATION '
        '-DPBAM_NATIVE_DWC3_SNAPSHOT -DPBAM_NATIVE_SDCC_LEGACY_SNAPSHOT '
        '-DPBAM_NATIVE_USB_WRAPPER_SNAPSHOT')
    context.write_text(text);inf.write_text(cfg)
    source_sha256={PKG+'/'+rel:sha(ws/PKG/rel) for rel in files}
    source_sha256.update({'BootShim/'+name:sha(ws/'BootShim'/name) for name in headers})
    return dict(version=1,terminal_before_dxe=True,source_ram_release=False,
        guard_modified=False,maximum_smc_calls=18,maximum_mmio_reads=18,
        events=list(range(33,51)),journal_rows=18,
        allowed_function_ids=[0x84000000,0x8400000a,0xc4000004],
        pages=[0x0700c000,0x070f8000,0x07824000],
        source_sha256=source_sha256,
        scope='Same-epoch compressed AP/USB/SDCC/DBM observation only; no RAM grant')
