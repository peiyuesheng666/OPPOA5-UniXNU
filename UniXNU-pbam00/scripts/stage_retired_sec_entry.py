"""Stage an explicit DEBUG SEC register/vector retirement entry, no RAM reclaim."""
from pathlib import Path
import hashlib
from stage_guard_epoch_profile import ROOT, PKG

def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def stage(workspace):
 ws=Path(workspace).resolve()
 if not ws.is_relative_to(Path('/root/pbam00-build')) or ws==ROOT/'uefi-pbam00':
  raise ValueError('disposable private build workspace required')
 sec=ws/PKG/'Sec';entry=sec/'BoardEntry.S';inf=sec/'BoundImageSec.inf'
 template=ROOT/'uefi-pbam00'/PKG/'Sec/RetiredBoardEntry.S'
 assert sha(entry)==sha(ROOT/'uefi-pbam00'/PKG/'Sec/BoardEntry.S'),'original entry required'
 cfg=inf.read_text();assert '-DPBAM_GUARD_EPOCH ' in cfg and 'PBAM_SEC_RETIRE_ENTRY' not in cfg
 before=dict(entry=sha(entry),inf=sha(inf))
 entry.write_bytes(template.read_bytes())
 cfg=cfg.replace('-DPBAM_GUARD_EPOCH ','-DPBAM_GUARD_EPOCH -DPBAM_SEC_RETIRE_ENTRY ')
 cfg+='\n  GCC:DEBUG_GCCNOLTO_AARCH64_PP_FLAGS = -DPBAM_GUARD_EPOCH -DPBAM_SEC_RETIRE_ENTRY\n'
 inf.write_text(cfg)
 return dict(enabled=True,phone_eligible=False,source_retirement_proven=False,
  before_sha256=before,entry_sha256=sha(entry),inf_sha256=sha(inf),
  template=str(template.relative_to(ROOT)),template_sha256=sha(template),
  scope='dead GPR/SIMD registers and early fail-stop vector only; FDT remains live, not CPU/DMA or full source ownership')
