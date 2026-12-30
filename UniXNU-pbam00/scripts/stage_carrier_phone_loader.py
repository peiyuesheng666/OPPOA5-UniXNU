"""Isolated DEBUG phone diagnostic: no model RAM ownership, timer or release."""
from pathlib import Path
import shutil
from stage_guard_epoch_profile import ROOT,PKG


def budget_journal(text,policy_header):
 """Pure phone-only overlay; keep shared upstream/platform sources unchanged."""
 include='#include "'+str(policy_header)+'"'
 anchor='            for (unsigned j=0;j<32;j++) {'
 assert text.count(anchor)==1 and 'PhoneJournalRecordSelected' not in text
 return include+'\n'+text.replace(anchor,'            if (!PhoneJournalRecordSelected(trace)) return 1;\n'+anchor)


def window_metrics(text):
 """Instrument existing allocator; retain selection, allocation and refusal."""
 start=text.index('AllocateWindow (KERNEL *Kernel, UINT64 WindowSize, EFI_PHYSICAL_ADDRESS *Address)')
 end=text.index('// The window of a kernel that accepts excluded ranges',start)
 body=text[start:end]
 decl='  UINT64                RunBytes;'
 assert body.count(decl)==1
 body=body.replace(decl,decl+'\n  UINTN                 PhoneAllocationAttempts = 0;')
 mark='  Status = GetMap (&Map, &Capacity, &Size, &Key, &Stride);'
 assert body.count(mark)==1
 body=body.replace(mark,mark+'\n  PhoneLoaderEvent(27,Status,EFI_ERROR(Status)?0:Size);')
 mark='    Status = gBS->AllocatePages (AllocateAddress, EfiLoaderCode, EFI_SIZE_TO_PAGES (WindowSize), &Candidate);'
 assert body.count(mark)==1
 body=body.replace(mark,'    PhoneAllocationAttempts++;\n'+mark)
 mark='  FreePool (Map);\n  return Status;'
 assert body.count(mark)==1
 body=body.replace(mark,'  PhoneLoaderEvent(28,EFI_SUCCESS,(UINTN)BestBytes);\n  PhoneLoaderEvent(29,EFI_SUCCESS,(UINTN)BestStart);\n  PhoneLoaderEvent(30,EFI_SUCCESS,PhoneAllocationAttempts);\n'+mark)
 return text[:start]+body+text[end:]

def stage(ws, *, xnu8792=False):
 ws=Path(ws).resolve();assert ws.is_relative_to(Path('/root/pbam00-build'))
 pkg=ws/PKG
 shutil.copytree(ROOT/'uefi-pbam00'/PKG/'Tests/CarrierPhoneLoaderDxe',pkg/'Tests/CarrierPhoneLoaderDxe')
 old=PKG+'/Tests/CarrierFatProbeDxe/CarrierFatProbeDxe.inf'
 new=PKG+'/Tests/CarrierPhoneLoaderDxe/CarrierPhoneLoaderDxe.inf'
 for name in ['Board.dsc','BoardSec.fdf']:
  p=pkg/name;t=p.read_text();assert old in t;t=t.replace(old,new);p.write_text(t)
 # The real-phone journal filled all 50 lines before FAT's return could be
 # recorded. Keep the existing format, slot extent and append-only integrity
 # checks; omit only 18 named display/source snapshot tags in this profile.
 # Apply policy AFTER validating the envelope, nonce, occupied prefix and
 # empty suffix, so filtering never bypasses malformed/foreign-slot rejection.
 journal=pkg/'Sec/DebugPstoreJournal.h'
 journal.write_text(budget_journal(journal.read_text(),pkg/'Tests/CarrierPhoneLoaderDxe/PhoneJournalBudget.h'))
 # No debugger observer is packaged in this phone profile.
 shutil.rmtree(pkg/'Tests/CarrierFatProbeDxe')
 target=ws/'DarwinBootPkg/Driver/DarwinBoot.c'
 abi=None
 if xnu8792:
  # Apply the pinned producer fix BEFORE instrumentation changes the source.
  # This changes both the field layout and the local copy capacity together.
  from stage_xnu8792_boot_abi import stage as stage_abi
  import hashlib
  abi=stage_abi(target.parent)
  header=ROOT/'uefi-pbam00'/PKG/'Drivers/HandoffDxe/Xnu8792BootArgs.h'
  shutil.copy2(header,target.parent/header.name)
  abi['header_sha256']=hashlib.sha256(header.read_bytes()).hexdigest()
 t=target.read_text()
 include='#include <Uefi.h>'
 assert t.count(include)==1
 t=t.replace(include,include+'\n#include "'+str(pkg/'Tests/CarrierPhoneLoaderDxe/PhoneLoaderJournal.h')+'"')
 hooks=[
 ('  Status = ReadFile (Root, Request->KernelPath, KERNEL_LIMIT, &Image, &ImageSize);',20,'ImageSize'),
 ('  Status = ParseKernel (Image, ImageSize, &Kernel);',21,'ImageSize'),
 ('  Status = ReadFile (Root, TreePath, SIZE_16MB, &Tree, &TreeSize);',22,'TreeSize'),
 ('  Status = ReadBootVideo (Video);',23,'0'),
 ('    Status = AllocateWindow (&Kernel, WindowSize, &Address);',24,'WindowSize'),
 ('    Status = AllocateSpan (&Kernel, WindowSize, WindowFloor, HeadSize, &Address);',25,'HeadSize')]
 for mark,phase,size in hooks:
  assert t.count(mark)>=1,mark
  # Size outputs may be uninitialized on error: conditional does not evaluate them.
  value='(UINTN)'+size if phase==24 else 'EFI_ERROR(Status)?0:(UINTN)'+size
  t=t.replace(mark,mark+'\n  PhoneLoaderEvent('+str(phase)+',Status,'+value+');')
 mark='  PlaceImage (Address, &Kernel, TreeSize, RamdiskBytes, TrustCacheSize, AddonSize, PolicySize, &Layout);'
 assert t.count(mark)==1
 t=t.replace(mark,'  PhoneLoaderEvent(26,EFI_SUCCESS,(UINTN)Allocated);\n  Status=EFI_ABORTED;goto Fail; /* diagnostic never writes/enters XNU */\n'+mark)
 t=window_metrics(t)
 target.write_text(t)
 p=ws/'DarwinBootPkg/Driver/DarwinBoot.inf';t=p.read_text()
 flags='-DPBAM_PHONE_LOADER_DIAGNOSTIC'
 if xnu8792:
  flags+=' -include '+str(target.parent/'Xnu8792BootArgs.h')
 t+='\n[BuildOptions]\n  GCC:DEBUG_GCCNOLTO_AARCH64_CC_FLAGS = '+flags+'\n';p.write_text(t)
 return dict(phone_profile=True,xnu8792_abi=abi,bounded_before_kernel_writes=True,whole_image_stays_reserved=True,
  source_ram_release=False,model_ram_test=False,model_timer_fixture=False,guard_modified=False,
  journal_policy='50 fixed append-only lines; omit 18 display/source snapshot tags, preserve guard/error/handoff/loader records',
  diagnostic='real RAMdisk/FAT/Loader.Boot; fresh slot0 events; stop before kernel placement writes; no XNU execution claim')
