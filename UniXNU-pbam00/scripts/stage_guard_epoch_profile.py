"""Opt-in staging only: never operate devices or change original source/profile.
Does not enable carrier reclaim. Requires a separately guarded bound-image workspace.
"""
from pathlib import Path
import hashlib,json
ROOT=Path(__file__).resolve().parents[2]
PKG='Platforms/OPPO/pbam00Pkg'
def stage(workspace):
 ws=Path(workspace).resolve()
 if ws==ROOT/'uefi-pbam00' or not ws.is_relative_to(Path('/root/pbam00-build')):
  raise ValueError('disposable /root/pbam00-build workspace required')
 paths={name:ws/name for name in ('BootShim/board_prepare.c',PKG+'/Sec/BoardSec.c',PKG+'/Sec/BoundImageSec.inf')}
 before={name:p.read_bytes() for name,p in paths.items()}
 assert all(b'PBAM_GUARD_EPOCH' not in data for data in before.values()),'no double staging'
 shim=before['BootShim/board_prepare.c'].decode()
 old='    if (!PbamArmDebugGuard(dt,fdt_totalsize(dt),&backend)) return 0;'
 assert shim.count(old)==1
 shim=shim.replace('#include "DebugGuard.h"','#include "DebugGuard.h"\n#include "GuardEpochNative.h"')
 shim=shim.replace(old,'    if (!PbamArmEpochDebugGuard(dt,fdt_totalsize(dt),&backend)) return 0;')
 sec=before[PKG+'/Sec/BoardSec.c'].decode()
 anchor='  if (!PbamEnableMmu ((UINTN)Copy, Dt))'
 assert sec.count(anchor)==1
 sec=sec.replace(anchor,'  PbamGuardEpoch GuardEpoch;\n  if (!PbamConsumeGuardEpoch(Dt,(unsigned)Bytes,&GuardEpoch)) return "SEC:GUARD_EPOCH\\n";\n'+anchor)
 sec='#include "../Library/DebugGuardLib/GuardEpochNative.h"\n'+sec
 inf=before[PKG+'/Sec/BoundImageSec.inf'].decode()
 inf=inf.replace('  BoardSec.c','  BoardSec.c\n  ../Library/DebugGuardLib/GuardEpoch.c\n  ../Library/DebugGuardLib/GuardEpochNative.c')
 inf=inf.replace('-DPBAM_IMAGE_RESERVE ','-DPBAM_IMAGE_RESERVE -DPBAM_GUARD_EPOCH ')
 for key,value in [('BootShim/board_prepare.c',shim),(PKG+'/Sec/BoardSec.c',sec),(PKG+'/Sec/BoundImageSec.inf',inf)]:
  paths[key].write_text(value)
 lib=ws/PKG/'Library/DebugGuardLib'
 for name in ('GuardEpoch.h','GuardEpoch.c','GuardEpochNative.h','GuardEpochNative.c'):
  (lib/name).write_bytes((ROOT/'uefi-pbam00'/PKG/'Library/DebugGuardLib'/name).read_bytes())
 # Caller must add these two units to the original Shim command, along with
 # PBAM_GUARD_EPOCH and the new header search path. No implicit default selection.
 return {'guard_call':'PbamArmEpochDebugGuard','phone_eligible':False,'reclaim_enabled':False,
  'shim_defines':['PBAM_GUARD_EPOCH'],
  'shim_sources':[str(lib/'GuardEpoch.c'),str(lib/'GuardEpochNative.c')],
  'shim_include':str(lib),'epoch_words':[192,228],
  'before_sha256':{k:hashlib.sha256(v).hexdigest() for k,v in before.items()},
  'after_sha256':{k:hashlib.sha256(p.read_bytes()).hexdigest() for k,p in paths.items()}}
