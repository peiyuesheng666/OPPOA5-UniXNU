"""Explicit local, QEMU-only late head-release seam; upstream refs unchanged."""
from pathlib import Path
import hashlib,difflib
from stage_guard_epoch_profile import ROOT
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def stage(workspace,*,xnu8792=False):
 ws=Path(workspace).resolve()
 if ws==Path('/root/pbam00-build') or not ws.is_relative_to(Path('/root/pbam00-build')):raise ValueError('private disk workspace required')
 pkg=ws/'DarwinBootPkg/Driver';c=pkg/'DarwinBoot.c';inf=pkg/'DarwinBoot.inf'
 original=c.read_text();text=original
 src=ROOT/'uefi-pbam00/Platforms/OPPO/pbam00Pkg/Tests/CarrierModelHeadRelease.c'
 (pkg/src.name).write_bytes(src.read_bytes())
 marker='STATIC UNIXNU_LOADER_PROTOCOL mLoader ='
 # A forward declaration before Boot, inserted ahead of a unique function.
 at=text.index('STATIC\nEFI_STATUS\nEFIAPI\nBoot (')
 text=text[:at]+'EFI_STATUS PbamReleaseModelCarrierHead(UINT64 HeadSize);\n\n'+text[at:]
 marker='    Status = AllocateSpan (&Kernel, WindowSize, WindowFloor, HeadSize, &Address);'
 assert text.count(marker)==2
 text=text.replace(marker,'    Status = PbamReleaseModelCarrierHead(HeadSize);\n    if (EFI_ERROR(Status)) { goto Fail; }\n'+marker,1)
 c.write_text(text)
 cfg=inf.read_text().replace('  DarwinBoot.c','  DarwinBoot.c\n  CarrierModelHeadRelease.c')
 cfg+='\n[BuildOptions]\n  GCC:DEBUG_*_AARCH64_CC_FLAGS = -DPBAM_QEMU_CARRIER_HEAD_RELEASE'+(' -DPBAM_QEMU_CARRIER_TIMER_WINDOW -include '+str(pkg/'Xnu8792BootArgs.h') if xnu8792 else '')+'\n'
 inf.write_text(cfg)
 patch=''.join(difflib.unified_diff(original.splitlines(True),text.splitlines(True),fromfile='upstream/DarwinBoot.c',tofile='private-qemu/DarwinBoot.c'))
 (ws/'carrier-model-head.patch').write_text(patch)
 return dict(simulation_only=True,phone_eligible=False,upstream_algorithm_changed=False,
  local_loader_seam=True,seam='after PlaceImage/HeadSize and before first AllocateSpan; allocation/exclusion algorithms unchanged',
  upstream_sha256=hashlib.sha256(original.encode()).hexdigest(),effective_sha256=sha(c),
  coordinator_sha256=sha(pkg/src.name),patch_sha256=sha(ws/'carrier-model-head.patch'))
