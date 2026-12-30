"""QEMU-only real SEC RAM test integration; never a phone memory grant."""
from pathlib import Path
import hashlib
from stage_guard_epoch_profile import ROOT,PKG
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def stage(workspace):
 ws=Path(workspace).resolve()
 if ws==Path('/root/pbam00-build') or not ws.is_relative_to(Path('/root/pbam00-build')):raise ValueError('private disk build required')
 sec=ws/PKG/'Sec';inf=sec/'BoundImageSec.inf';c=sec/'CarrierFreshContextSec.c'
 cfg=inf.read_text();ct=c.read_text();assert 'PBAM_CARRIER_CPU_ROOTS' in cfg and 'PBAM_QEMU_CARRIER_RAM_TEST' not in cfg
 before={p.name:sha(p) for p in [inf,c]}
 files=['Sec/CarrierModelRamTestSec.c','Library/MemoryMapLib/BootCarrierTest.c']
 for rel in files:(ws/PKG/rel).write_bytes((ROOT/'uefi-pbam00'/PKG/rel).read_bytes())
 mark='STATIC CONST EFI_GUID EntryGuid=';assert ct.count(mark)==1
 ct=ct.replace(mark,'EFI_STATUS PbamModelTestCarrierPages(PbamFreshCarrierContext *Context);\n'+mark)
 mark=' LoadDxeCoreFromFv(NULL,0);';assert ct.count(mark)==1
 ct=ct.replace(mark,' s=PbamModelTestCarrierPages(&context);\n if(EFI_ERROR(s))PbamCarrierFreshContextRefuse(s);\n'+mark);c.write_text(ct)
 cfg=cfg.replace('  CarrierCpuRoots.c','  CarrierCpuRoots.c\n  CarrierModelRamTestSec.c\n  ../Library/MemoryMapLib/BootCarrierTest.c')
 cfg=cfg.replace('-DPBAM_CARRIER_CPU_ROOTS','-DPBAM_CARRIER_CPU_ROOTS -DPBAM_QEMU_CARRIER_RAM_TEST');inf.write_text(cfg)
 return dict(enabled=True,simulation_only=True,phone_eligible=False,flash_eligible=False,
  fixture='Whole QEMU loader Image is exclusive initialized RAM; parked APs/no programmed DMA. Not a phone provider.',
  head_released=False,before=before,after={p.name:sha(p) for p in [inf,c]},source_sha256={rel:sha(ws/PKG/rel) for rel in files})
