"""Explicit standard read-only PSCI phone diagnostic, terminal before DXE."""
from pathlib import Path
from stage_guard_epoch_profile import ROOT,PKG
from stage_carrier_cpu_roots import sha

def stage(workspace):
 ws=Path(workspace).resolve()
 if ws==Path('/root/pbam00-build') or not ws.is_relative_to(Path('/root/pbam00-build')):
  raise ValueError('private disk build required')
 sec=ws/PKG/'Sec';c=sec/'CarrierFreshContextSec.c';inf=sec/'BoundImageSec.inf'
 text=c.read_text();cfg=inf.read_text()
 assert text.count(' PhoneLoaderEvent(32,EFI_SUCCESS,sizeof context);')==1
 assert 'PBAM_QEMU_CARRIER' not in cfg and 'PBAM_PHONE_CARRIER_DMA_OBSERVATION' not in cfg
 paths=[('BootShim/ReadOnlyPsci.h','BootShim/ReadOnlyPsci.h'),(PKG+'/Sec/CarrierPhonePsciSec.c',PKG+'/Sec/CarrierPhonePsciSec.c')]
 for src,dst in paths:(ws/dst).write_bytes((ROOT/'uefi-pbam00'/src).read_bytes())
 anchor='STATIC CONST EFI_GUID EntryGuid=';assert text.count(anchor)==1
 text=text.replace(anchor,'__attribute__((noreturn)) VOID PbamObservePhonePsci(PbamFreshCarrierContext *Context);\n'+anchor)
 anchor=' LoadDxeCoreFromFv(NULL,0);';assert text.count(anchor)==1
 text=text.replace(anchor,' PbamObservePhonePsci(&context); /* terminal standard PSCI query */\n'+anchor)
 cfg=cfg.replace('  CarrierCpuRoots.c','  CarrierCpuRoots.c\n  CarrierPhonePsciSec.c')
 cfg=cfg.replace('-DPBAM_PHONE_LOADER_DIAGNOSTIC','-DPBAM_PHONE_LOADER_DIAGNOSTIC -DPBAM_PHONE_PSCI_OBSERVATION')
 c.write_text(text);inf.write_text(cfg)
 return dict(version=1,terminal_before_dxe=True,source_ram_release=False,guard_modified=False,
  maximum_smc_calls=18,allowed_function_ids=[0x84000000,0x8400000a,0xc4000004],
  source_sha256={src:sha(ws/dst) for src,dst in paths},
  scope='Declared PSCI VERSION/FEATURES and two AFFINITY_INFO level0 samples per CPU only; no park/DMA/RAM grant')
