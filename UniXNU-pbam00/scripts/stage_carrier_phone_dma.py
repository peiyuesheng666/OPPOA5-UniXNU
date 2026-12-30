"""Explicit same-epoch phone observation; no model provider, RAM grant or DXE."""
from pathlib import Path
from stage_guard_epoch_profile import ROOT,PKG
from stage_carrier_cpu_roots import sha

def stage(workspace):
    ws=Path(workspace).resolve()
    if ws == Path('/root/pbam00-build') or not ws.is_relative_to(Path('/root/pbam00-build')):
        raise ValueError('private disk build required')
    sec=ws/PKG/'Sec'; c=sec/'CarrierFreshContextSec.c'; inf=sec/'BoundImageSec.inf'
    text=c.read_text(); cfg=inf.read_text()
    assert text.count(' PhoneLoaderEvent(32,EFI_SUCCESS,sizeof context);')==1
    assert 'PBAM_QEMU_CARRIER' not in cfg
    files=['Sec/CarrierPhoneDmaSec.c',
        'Library/MemoryMapLib/Dwc3ObservationMapping.c','Library/MemoryMapLib/Dwc3ObservationMapping.h',
        'Library/MemoryMapLib/ReadOnlyDwc3Mu.h',
        'Library/MemoryMapLib/SdccLegacyObservationMapping.c','Library/MemoryMapLib/SdccLegacyObservationMapping.h',
        'Library/MemoryMapLib/ReadOnlySdccLegacyMu.h']
    for rel in files:
        (ws/PKG/rel).write_bytes((ROOT/'uefi-pbam00'/PKG/rel).read_bytes())
    for name in ['ReadOnlyCarrierDma.h','ReadOnlyDwc3.h','ReadOnlySdccLegacy.h']:
        (ws/'BootShim'/name).write_bytes((ROOT/'uefi-pbam00/BootShim'/name).read_bytes())
    anchor='STATIC CONST EFI_GUID EntryGuid='
    assert text.count(anchor)==1
    text=text.replace(anchor,'__attribute__((noreturn)) VOID PbamObservePhoneCarrierDma(PbamFreshCarrierContext *Context);\n'+anchor)
    anchor=' LoadDxeCoreFromFv(NULL,0);'
    assert text.count(anchor)==1
    text=text.replace(anchor,' PbamObservePhoneCarrierDma(&context); /* terminal diagnostic */\n'+anchor)
    cfg=cfg.replace('  CarrierCpuRoots.c','  CarrierCpuRoots.c\n  CarrierPhoneDmaSec.c\n  ../Library/MemoryMapLib/Dwc3ObservationMapping.c\n  ../Library/MemoryMapLib/SdccLegacyObservationMapping.c')
    cfg=cfg.replace('-DPBAM_PHONE_LOADER_DIAGNOSTIC','-DPBAM_PHONE_LOADER_DIAGNOSTIC -DPBAM_PHONE_CARRIER_DMA_OBSERVATION -DPBAM_NATIVE_DWC3_SNAPSHOT -DPBAM_NATIVE_SDCC_LEGACY_SNAPSHOT')
    c.write_text(text);inf.write_text(cfg)
    return dict(version=1,terminal_before_dxe=True,source_ram_release=False,guard_modified=False,
        maximum_mmio_reads=16,pages=[0x0700c000,0x07824000],source_sha256={rel:sha(ws/PKG/rel) for rel in files},
        scope='Same-epoch read-only samples only; no complete DMA/AP retirement or RAM ownership grant')
