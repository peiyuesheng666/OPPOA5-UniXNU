"""Private expanded Image v2 reservation profile; no reclaim or deployment.
Source contracts differ from the fixed stock-size diagnostic: never relax it.
"""
from pathlib import Path
import hashlib
from stage_guard_epoch_profile import ROOT, PKG

def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def stage(workspace, sparse_read=False, arena_64m=False):
 ws=Path(workspace).resolve()
 if not ws.is_relative_to(Path('/root/pbam00-build')) or ws==ROOT/'uefi-pbam00':
  raise ValueError('disposable private build workspace required')
 prep=ws/'BootShim/board_prepare.c';sec=ws/PKG/'Sec/BoardSec.c';inf=ws/PKG/'Sec/BoundImageSec.inf'
 files=[prep,sec,inf];before={str(p.relative_to(ws)):sha(p) for p in files}
 assert 'PbamArmEpochDebugGuard' in prep.read_text()
 assert 'PBAM_SEC_RETIRE_ENTRY' in inf.read_text()
 assert 'PBAM_EXPANDED_CARRIER' not in prep.read_text()
 lib=ws/PKG/'Library/MemoryMapLib'
 for name in ['CarrierImageSource.h','CarrierImageSource.c','CarrierImageHandoff.h','CarrierImageHandoff.c','CarrierImageHob.h','CarrierImageHob.c']:
  (lib/name).write_bytes((ROOT/'uefi-pbam00'/PKG/'Library/MemoryMapLib'/name).read_bytes())
 for name in ['CarrierImageBoundSec.c','CarrierImageTiming.h']:
  (ws/PKG/'Sec'/name).write_bytes((ROOT/'uefi-pbam00'/PKG/'Sec'/name).read_bytes())
 text=prep.read_text()
 replacements={
  'PBAM_NATIVE_IMAGE_SOURCE':'PBAM_CARRIER_IMAGE_SOURCE',
  'NativeImageTiming.h':'CarrierImageTiming.h',
  'PbamNativeImageObservation':'PbamCarrierImageObservation',
  'PbamNativeImageTimingReplace':'PbamCarrierImageTimingReplace',
  'PbamObserveNativeImageSource':'PbamObserveCarrierImageSource',
  'PbamPublishImageHandoff':'PbamPublishCarrierHandoff',
  'PBAM_IMAGE_SHIM_RVA':'PBAM_CARRIER_IMAGE_SHIM_RVA',
  'PBAM_IMAGE_STARTUP_RVA':'PBAM_CARRIER_IMAGE_STARTUP_RVA',
  'PBAM_IMAGE_HANDOFF_WORDS':'PBAM_CARRIER_IMAGE_HANDOFF_WORDS',
  'PBAM_IMAGE_HANDOFF_WORD':'PBAM_CARRIER_IMAGE_HANDOFF_WORD',
  'PBAM_IMAGE_OK':'PBAM_CARRIER_IMAGE_OK',
  'PBAM_IMAGE_FAILURE':'PBAM_CARRIER_IMAGE_FAILURE',
 }
 # Longest tokens first; WORD must not replace a prefix twice.
 import re
 pattern=re.compile('|'.join(map(re.escape,sorted(replacements,key=len,reverse=True))))
 text=pattern.sub(lambda m:replacements[m.group()],text)
 text=text.replace('#include "NativeImageRun.h"','#include "NativeImageRun.h"\n#include "CarrierImageHandoff.h"')
 assert text.count('fdt_totalsize(dt),slot,0x41354732u,&expected,&binding)')==1
 text=text.replace('fdt_totalsize(dt),slot,0x41354732u,&expected,&binding)',
                   'fdt_totalsize(dt),slot,PBAM_CARRIER_IMAGE_PUBLISH_STAGE,&expected,&binding)')

 text='#if !defined(PBAM_EXPANDED_CARRIER) || defined(MDEPKG_NDEBUG)\n#error Explicit DEBUG expanded source profile required\n#endif\n'+text
 prep.write_text(text)
 t=sec.read_text();assert t.count('PbamReserveBoundNativeImage')==2
 t=t.replace('PbamReserveBoundNativeImage','PbamReserveBoundCarrierImage');sec.write_text(t)
 t=inf.read_text()
 if arena_64m:
  t += (chr(10) + "[BuildOptions]" + chr(10)
        + "  GCC:DEBUG_*_AARCH64_CC_FLAGS = -DPBAM_UEFI_ARENA_64M" + chr(10)
        + "  GCC:DEBUG_*_AARCH64_PP_FLAGS = -DPBAM_UEFI_ARENA_64M" + chr(10))
 for old,new in [('NativeImageBoundSec.c','CarrierImageBoundSec.c'),('NativeImageHandoff.c','CarrierImageHandoff.c'),('NativeImageSource.c','CarrierImageSource.c'),('NativeImageHob.c','CarrierImageHob.c')]:
  assert t.count(old)==1,old;t=t.replace(old,new)
 t=t.replace('-DPBAM_IMAGE_RESERVE ','-DPBAM_IMAGE_RESERVE -DPBAM_EXPANDED_CARRIER ');inf.write_text(t)

 if sparse_read:
  for name in ['SparseCarrierPayload.h','SparseCarrierPayload.c','BootCarrierHob.h','BootCarrierHob.c','BootCarrierReclaim.h','BootCarrierReclaim.c']:
   (lib/name).write_bytes((ROOT/'uefi-pbam00'/PKG/'Library/MemoryMapLib'/name).read_bytes())
  # Expand staged UNXNFAT1 chunk limit to 64 (for 50+ MiB prelinked iOS 16 kernelcache) without touching baseline files.
  sp_h=(lib/'SparseCarrierPayload.h').read_text().replace('#define PBAM_PACKED_MAX_CHUNKS 20u','#define PBAM_PACKED_MAX_CHUNKS 64u')
  (lib/'SparseCarrierPayload.h').write_text(sp_h)
  br_h=(lib/'BootCarrierReclaim.h').read_text().replace('#define PBAM_CARRIER_MAX_LIVE 64u','#define PBAM_CARRIER_MAX_LIVE 96u')
  (lib/'BootCarrierReclaim.h').write_text(br_h)
  for name in ['CarrierSparseReadSec.c','CarrierSparseEntrySec.c','CarrierFreshContextSec.c']:
   (ws/PKG/'Sec'/name).write_bytes((ROOT/'uefi-pbam00'/PKG/'Sec'/name).read_bytes())
  for staged_name in ['CarrierSparseReadSec.c','CarrierSparseEntrySec.c','CarrierFreshContextSec.c']:
   staged=ws/PKG/'Sec'/staged_name
   text=staged.read_text()
   assert '0x2f4c000' in text or '0x12fcc000' in text, staged_name
   text=text.replace('0x2f4c000','0x1f80000').replace('0x12fcc000','0x12000000')
   staged.write_text(text)
  t=sec.read_text();mark='  BoardStage (1, 0x41355332);';assert t.count(mark)==1
  t=t.replace('BOOLEAN PbamEnableMmu (UINTN Copy, UINTN Original);','EFI_STATUS PbamMapBoundCarrierResidents(UINTN Copy,UINTN Original,UINTN Bytes);\nBOOLEAN PbamEnableMmu (UINTN Copy, UINTN Original);')
  t=t.replace(mark,'  if (EFI_ERROR(PbamMapBoundCarrierResidents((UINTN)Copy,Dt,Bytes))) return "SEC:CARRIER_SPARSE_READ\\n";\n'+mark)
  sec.write_text(t)
  t=inf.read_text()
  t=t.replace('  BoardMmu.c','  BoardMmu.c\n  CarrierSparseReadSec.c\n  ../Library/MemoryMapLib/SparseCarrierPayload.c\n  ../Library/MemoryMapLib/BootCarrierHob.c\n  ../Library/MemoryMapLib/BootCarrierReclaim.c')
  t=t.replace('-DPBAM_EXPANDED_CARRIER ','-DPBAM_EXPANDED_CARRIER -DPBAM_CARRIER_SPARSE_READ ');inf.write_text(t)
 assert 'PbamObserveNativeImageSource' not in text and 'PbamPublishImageHandoff' not in text
 return dict(phone_eligible=False,reclaim_enabled=False,arena_64m=arena_64m,arena_bytes=(0x10000000 if arena_64m else 0x02000000),image_declared_bytes=0x3380000,
  handoff_magic=0x41354348,handoff_version=2,sparse_read=sparse_read,
  before_sha256=before,after_sha256={str(p.relative_to(ws)):sha(p) for p in files},
  shim_defines=['PBAM_EXPANDED_CARRIER','PBAM_CARRIER_IMAGE_SOURCE'],
  scope=('Full privately staged Shim/SEC expanded observer, exact whole-Image reservation and post-MMU resident-only RO/XP mapper; compiled but not executed here; no release, initialization or physical ownership proof' if sparse_read else 'Full privately staged Shim/SEC expanded header observer and exact parent reservation only; no payload release, mappings, initialization or physical ownership proof'))
