"""Explicit non-destructive fresh-SEC continuation in a disposable DEBUG build."""
from pathlib import Path
import hashlib
from stage_guard_epoch_profile import ROOT,PKG

def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def stage(workspace):
 ws=Path(workspace).resolve()
 if ws==Path('/root/pbam00-build') or not ws.is_relative_to(Path('/root/pbam00-build')):
  raise ValueError('private single-use project workspace required')
 sec=ws/PKG/'Sec';inf=sec/'BoundImageSec.inf';cfg=inf.read_text()
 assert 'PBAM_CARRIER_FRESH_DXE_STACK' in cfg and 'PBAM_CARRIER_SPARSE_ENTRY' in cfg
 assert 'PBAM_CARRIER_FRESH_CONTEXT' not in cfg
 assert b'PBAM_CARRIER_FRESH_CONTEXT' in (sec/'CarrierFreshDxeStack.S').read_bytes()
 files=['Sec/CarrierFreshContextSec.h','Sec/CarrierFreshContextSec.c',
  'Library/MemoryMapLib/BootCarrierNative.h','Library/MemoryMapLib/BootCarrierNative.c',
  'Library/MemoryMapLib/BootCarrierTest.h']
 before=sha(inf)
 for rel in files:
  (ws/PKG/rel).write_bytes((ROOT/'uefi-pbam00'/PKG/rel).read_bytes())
 staged=sec/'CarrierFreshContextSec.c'
 text=staged.read_text()
 assert '0x2f4c000' in text or '0x12fcc000' in text
 staged.write_text(text.replace('0x2f4c000','0x1f80000').replace('0x12fcc000','0x12000000'))
 cfg=cfg.replace('  CarrierFreshDxeStack.S','  CarrierFreshDxeStack.S\n  CarrierFreshContextSec.c\n  ../Library/MemoryMapLib/BootCarrierNative.c')
 cfg=cfg.replace('-DPBAM_CARRIER_FRESH_DXE_STACK','-DPBAM_CARRIER_FRESH_DXE_STACK -DPBAM_CARRIER_FRESH_CONTEXT -DPBAM_BOOT_CARRIER_TEST')
 inf.write_text(cfg)
 return dict(enabled=True,before_inf_sha256=before,after_inf_sha256=sha(inf),
  source_sha256={rel:sha(ws/PKG/rel) for rel in files},phone_eligible=False,
  reclaim_enabled=False,initialized_prefix_granted=False,
  scope='Actual fresh-stack C continuation reconstructs inventory/absolute epoch from bounded current HOB/log/FDT; no old caller pointers; no Image write/map/release or watchdog mutation')
