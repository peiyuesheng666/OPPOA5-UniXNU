"""Opt-in disposable DEBUG carrier SEC stack retirement; no RAM release."""
from pathlib import Path
import hashlib
from stage_guard_epoch_profile import ROOT,PKG

def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def stage(workspace):
 ws=Path(workspace).resolve()
 if ws==Path('/root/pbam00-build') or not ws.is_relative_to(Path('/root/pbam00-build')):
  raise ValueError('private single-use project workspace required')
 sec=ws/PKG/'Sec';c=sec/'BoardSec.c';inf=sec/'BoundImageSec.inf'
 t=c.read_text();cfg=inf.read_text()
 assert 'PBAM_CARRIER_SPARSE_ENTRY' in cfg and 'PBAM_SEC_RETIRE_ENTRY' in cfg
 assert 'PBAM_CARRIER_FRESH_DXE_STACK' not in cfg
 assert t.count('  LoadDxeCoreFromFv (NULL, 0);')==1
 before=dict(caller_sha256=sha(c),inf_sha256=sha(inf))
 src=ROOT/'uefi-pbam00'/PKG/'Sec/CarrierFreshDxeStack.S'
 (sec/src.name).write_bytes(src.read_bytes())
 t=t.replace('BOOLEAN PbamEnableMmu (UINTN Copy, UINTN Original);',
   '__attribute__((noreturn)) VOID PbamEnterDxeWithFreshStack(VOID);\nBOOLEAN PbamEnableMmu (UINTN Copy, UINTN Original);')
 t=t.replace('  LoadDxeCoreFromFv (NULL, 0);','  PbamEnterDxeWithFreshStack();')
 c.write_text(t)
 cfg=cfg.replace('  BoardEntry.S','  BoardEntry.S\n  CarrierFreshDxeStack.S')
 cfg=cfg.replace('-DPBAM_SEC_RETIRE_ENTRY ', '-DPBAM_SEC_RETIRE_ENTRY -DPBAM_CARRIER_FRESH_DXE_STACK ')
 # PP_FLAGS ends after the retired-entry flag in the original staging helper.
 cfg=cfg.replace('-DPBAM_SEC_RETIRE_ENTRY\n','-DPBAM_SEC_RETIRE_ENTRY -DPBAM_CARRIER_SPARSE_ENTRY -DPBAM_CARRIER_FRESH_DXE_STACK\n')
 inf.write_text(cfg)
 return dict(enabled=True,source_sha256=sha(src),before=before,caller_sha256=sha(c),inf_sha256=sha(inf),
  stack_bytes=0x40000,source_reclaim_enabled=False,phone_eligible=False,
  scope='actual non-returning SEC->original Mu DXE loader boundary, old reserved SEC stack erased and dead GPR/SIMD cleared; not other CPU/system-register/DMA/source ownership proof')
