"""Explicit primary-EL1 dormant-root retirement; no source RAM grant."""
from pathlib import Path
import hashlib
from stage_guard_epoch_profile import ROOT,PKG

def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def stage(workspace):
 ws=Path(workspace).resolve()
 if ws==Path('/root/pbam00-build') or not ws.is_relative_to(Path('/root/pbam00-build')):
  raise ValueError('private single-use project disk workspace required')
 sec=ws/PKG/'Sec';inf=sec/'BoundImageSec.inf';asm=sec/'CarrierFreshDxeStack.S';c=sec/'CarrierFreshContextSec.c'
 cfg=inf.read_text();t=asm.read_text();ct=c.read_text()
 assert 'PBAM_CARRIER_FRESH_CONTEXT' in cfg and 'PBAM_CARRIER_CPU_ROOTS' not in cfg
 before={p.name:sha(p) for p in [inf,asm,c]}
 for name in ['CarrierCpuRoots.inc','CarrierCpuRoots.c']:
  (sec/name).write_bytes((ROOT/'uefi-pbam00'/PKG/'Sec'/name).read_bytes())
 mark='    // Point SP above the entire reserved stack before erasing any old frame.'
 assert t.count(mark)==1;t=t.replace(mark,(sec/'CarrierCpuRoots.inc').read_text()+'\n'+mark)
 asm.write_text(t)
 mark=' PbamFreshCarrierContext context;'
 assert ct.count(mark)==1
 ct=ct.replace(mark,' EFI_STATUS roots=PbamCheckCarrierCpuRoots();\n if(EFI_ERROR(roots))PbamCarrierFreshContextRefuse(roots);\n'+mark)
 mark='STATIC CONST EFI_GUID EntryGuid='
 assert ct.count(mark)==1;ct=ct.replace(mark,'EFI_STATUS PbamCheckCarrierCpuRoots(VOID);\n'+mark)
 c.write_text(ct)
 cfg=cfg.replace('  CarrierFreshContextSec.c','  CarrierFreshContextSec.c\n  CarrierCpuRoots.c')
 cfg=cfg.replace('-DPBAM_CARRIER_FRESH_CONTEXT','-DPBAM_CARRIER_FRESH_CONTEXT -DPBAM_CARRIER_CPU_ROOTS')
 inf.write_text(cfg)
 return dict(enabled=True,before=before,after={p.name:sha(p) for p in [inf,asm,c]},
  source_sha256={n:sha(sec/n) for n in ['CarrierCpuRoots.inc','CarrierCpuRoots.c']},
  cleared=['SP_EL0','TPIDRRO_EL0','TPIDR_EL1'],exception_return='owned refusal PC with SPSR_EL1=masked EL1h',
  preserved_HOB_root='TPIDR_EL0==SEC_ARENA_BASE',phone_eligible=False,RAM_released=False,
  scope='Primary-EL1 dormant pointer roots only; no AP/DMA/EL2/EL3, source-initialization or memory-ownership proof')
