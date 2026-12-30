"""Build-only DEBUG SEC RAM experiment, explicitly ineligible for deployment."""
from pathlib import Path
import difflib
from stage_guard_epoch_profile import ROOT,PKG
from stage_carrier_cpu_roots import sha

def stage(workspace):
 ws=Path(workspace).resolve()
 if ws==Path('/root/pbam00-build') or not ws.is_relative_to(Path('/root/pbam00-build')):
  raise ValueError('private disk build workspace required')
 sec=ws/PKG/'Sec';inf=sec/'BoundImageSec.inf';context=sec/'CarrierFreshContextSec.c'
 cfg=inf.read_text();text=context.read_text()
 for needed in ['PBAM_CARRIER_FRESH_CONTEXT','PBAM_CARRIER_CPU_ROOTS','PBAM_PHONE_LOADER_DIAGNOSTIC']:
  assert needed in cfg
 for forbidden in ['PBAM_QEMU_CARRIER','PBAM_PHONE_LIFECYCLE_OBSERVATION',
                   'PBAM_PHONE_CARRIER_DMA_OBSERVATION','PBAM_PHONE_PSCI_OBSERVATION',
                   'PBAM_PHONE_BOOT_RAM_EXPERIMENT']:
  assert forbidden not in cfg
 files=['Sec/CarrierPhoneBootRamSec.c','Sec/CarrierPhoneRamPreflightSec.c',
   'Library/MemoryMapLib/PhoneRamObservation.h',
   *['Library/MemoryMapLib/'+name for name in
      ['Dwc3ObservationMapping.c','Dwc3ObservationMapping.h','ReadOnlyDwc3Mu.h',
       'SdccLegacyObservationMapping.c','SdccLegacyObservationMapping.h','ReadOnlySdccLegacyMu.h',
       'UsbWrapperObservationMapping.c','UsbWrapperObservationMapping.h','ReadOnlyUsbWrapperMu.h']],
   *['Library/MemoryMapLib/'+name for name in
    ['PhoneBootRam.h','PhoneBootRamPlan.c','PhoneBootRamTest.c',
     'PhoneBootRamMmu.h','PhoneBootRamMmu.c','PhoneBootRamPrepare.h','PhoneBootRamPrepare.c','PhoneBootRamHandoff.h',
     'PhoneBootRamHandoff.c','PhoneBootRamHandoffNative.c',
     'OwnedRam.h','OwnedRam.c']]]
 release_files=['Tests/CarrierPhoneLoaderDxe/'+n for n in
   ['PhoneBootRamRelease.h','PhoneBootRamRelease.c','PhoneRamJournalBudget.h']]
 files+=release_files
 for rel in files:
  (ws/PKG/rel).write_bytes((ROOT/'uefi-pbam00'/PKG/rel).read_bytes())
 headers=['ReadOnlyCarrierDma.h','ReadOnlyDwc3.h','ReadOnlySdccLegacy.h',
          'ReadOnlyPsci.h','ReadOnlyUsbWrapper.h']
 for name in headers:
  (ws/'BootShim'/name).write_bytes((ROOT/'uefi-pbam00/BootShim'/name).read_bytes())
 anchor='STATIC CONST EFI_GUID EntryGuid=';assert text.count(anchor)==1
 text=text.replace(anchor,'EFI_STATUS PbamPreparePhoneRamFromFreshContext(PbamFreshCarrierContext *Context);\n'+anchor)
 anchor=' LoadDxeCoreFromFv(NULL,0);';assert text.count(anchor)==1
 text=text.replace(anchor,
   ' s=PbamPreparePhoneRamFromFreshContext(&context);\n'
   ' if(EFI_ERROR(s))PbamCarrierFreshContextRefuse(s);\n'+anchor)
 context.write_text(text)
 units=['CarrierPhoneBootRamSec.c','CarrierPhoneRamPreflightSec.c',
  '../Library/MemoryMapLib/Dwc3ObservationMapping.c',
  '../Library/MemoryMapLib/SdccLegacyObservationMapping.c',
  '../Library/MemoryMapLib/UsbWrapperObservationMapping.c',*['../Library/MemoryMapLib/'+n for n in
  ['PhoneBootRamPlan.c','PhoneBootRamTest.c','PhoneBootRamMmu.c','PhoneBootRamPrepare.c','OwnedRam.c']]]
 anchor='  CarrierCpuRoots.c';assert cfg.count(anchor)==1
 cfg=cfg.replace(anchor,anchor+'\n  '+'\n  '.join(units))
 cfg=cfg.replace('-DPBAM_CARRIER_CPU_ROOTS','-DPBAM_CARRIER_CPU_ROOTS -DPBAM_PHONE_BOOT_RAM_EXPERIMENT '
  '-DPBAM_NATIVE_DWC3_SNAPSHOT -DPBAM_NATIVE_SDCC_LEGACY_SNAPSHOT -DPBAM_NATIVE_USB_WRAPPER_SNAPSHOT')
 assert cfg.count('[Guids]')==1 and cfg.count('  gFdtHobGuid')==1
 cfg=cfg.replace('  gFdtHobGuid','  gFdtHobGuid\n  gDxeMemoryProtectionSettingsGuid')
 if '  MdeModulePkg/MdeModulePkg.dec' not in cfg:
  cfg=cfg.replace('  MdePkg/MdePkg.dec','  MdePkg/MdePkg.dec\n  MdeModulePkg/MdeModulePkg.dec')
 if '  CacheMaintenanceLib' not in cfg:
  cfg=cfg.replace('  ArmMmuLib','  ArmMmuLib\n  CacheMaintenanceLib')
 inf.write_text(cfg)
 # Preserve the ordinary one-arena parser in source/default builds. Patch only
 # this private explicit experiment and bind the exact result into the ledger.
 from stage_phone_boot_ram_timer import patch as timer_patch
 timer=ws/PKG/'Library/MemoryMapLib/Ppi20TimerNative.c'
 timer_before=timer.read_text();timer_after=timer_patch(timer_before)
 timer.write_text(timer_after)
 tinf=ws/PKG/'Drivers/Ppi20TimerDxe/Ppi20TimerDxe.inf'
 timer_inf=tinf.read_text()
 timer_units=['../../Library/MemoryMapLib/'+n for n in
  ['PhoneBootRamHandoff.c','PhoneBootRamHandoffNative.c','NativeImageRun.c','../DebugGuardLib/GuardEpoch.c']]
 assert timer_inf.count('[Sources]')==1 and timer_inf.count('[Guids]')==1
 timer_inf=timer_inf.replace('[Sources]','[Sources]'+chr(10)+'  '+(chr(10)+'  ').join(timer_units),1)
 timer_inf=timer_inf.replace('[Guids]','[Guids]'+chr(10)+'  gDxeMemoryProtectionSettingsGuid',1)
 if '  MdeModulePkg/MdeModulePkg.dec' not in timer_inf:
  timer_inf=timer_inf.replace('  MdePkg/MdePkg.dec','  MdePkg/MdePkg.dec'+chr(10)+'  MdeModulePkg/MdeModulePkg.dec',1)
 timer_inf=timer_inf.replace('-DPBAM_NATIVE_PERIODIC_TIMER','-DPBAM_NATIVE_PERIODIC_TIMER -DPBAM_PHONE_BOOT_RAM_EXPERIMENT -DPBAM_IMAGE_RESERVE')
 tinf.write_text(timer_inf)
 journal=ws/PKG/'Sec/DebugPstoreJournal.h'
 jtext=journal.read_text()
 old_include=str(ws/PKG/'Tests/CarrierPhoneLoaderDxe/PhoneJournalBudget.h')
 new_include=str(ws/PKG/'Tests/CarrierPhoneLoaderDxe/PhoneRamJournalBudget.h')
 assert jtext.count(old_include)==1
 journal.write_text(jtext.replace(old_include,new_include))
 # CPU memory attributes must exist before the APRIORI diagnostic calls Boot.
 # Only move the real CPU driver here; do not import the QEMU timer topology
 # adapter or claim that the ordinary phone timer accepts extra RAM already.
 fdf=ws/PKG/'BoardSec.fdf';text=fdf.read_text()
 marker='APRIORI DXE {\n';assert text.count(marker)==1
 cpu=PKG+'/Tests/PeriodicCpuDxe/CpuDxe.inf'
 text=text.replace(marker,marker+'  INF '+cpu+'\n');fdf.write_text(text)
 loader=ws/'DarwinBootPkg/Driver/DarwinBoot.c';text=loader.read_text()
 marker='#include <Uefi.h>';assert text.count(marker)==1
 text=text.replace(marker,marker+'\n#include "'+str(ws/PKG/'Tests/CarrierPhoneLoaderDxe/PhoneBootRamRelease.h')+'"')
 marker='    Status = AllocateWindow (&Kernel, WindowSize, &Address);'
 assert text.count(marker)==1
 text=text.replace(marker,
   '    UINT64 PhoneReleasedBytes=0;\n'
   '    Status=PbamReleasePhoneBootRam(&PhoneReleasedBytes);\n'
   '    PhoneLoaderEvent(75,Status,(UINTN)PhoneReleasedBytes);\n'
   '    if(EFI_ERROR(Status)){goto Fail;}\n'+marker)
 loader.write_text(text)
 linf=ws/'DarwinBootPkg/Driver/DarwinBoot.inf';text=linf.read_text()
 units=['../../'+PKG+'/'+n for n in release_files if n.endswith('.c')]
 units+=['../../'+PKG+'/Library/MemoryMapLib/PhoneBootRamHandoff.c',
         '../../'+PKG+'/Library/MemoryMapLib/PhoneBootRamHandoffNative.c',
         '../../'+PKG+'/Library/MemoryMapLib/NativeImageRun.c',
         '../../'+PKG+'/Library/DebugGuardLib/GuardEpoch.c']
 text=text.replace('[Sources]','[Sources]\n  '+'\n  '.join(units),1)
 text=text.replace('  MdePkg/MdePkg.dec','  MdePkg/MdePkg.dec\n  MdeModulePkg/MdeModulePkg.dec',1)
 text=text.replace('[Protocols]','[Protocols]\n  gEfiCpuArchProtocolGuid\n  gEfiMemoryAttributeProtocolGuid',1)
 text=text.replace('[Guids]','[Guids]\n  gDxeMemoryProtectionSettingsGuid',1)
 text=text.replace('-DPBAM_PHONE_LOADER_DIAGNOSTIC','-DPBAM_PHONE_LOADER_DIAGNOSTIC -DPBAM_PHONE_BOOT_RAM_EXPERIMENT -DPBAM_IMAGE_RESERVE')
 linf.write_text(text)
 return dict(version=1,build_only=True,phone_eligible=False,flash_eligible=False,
   source_ram_release=False,guard_modified=False,new_ram_bytes=0x12000000,
   all_new_ram_held_in_sec_as_data=True,dxe_release_implemented=True,
   dxe_release_runtime_verified=False,timer_extra_ram_topology_implemented=True,timer_extra_ram_runtime_verified=False,
   release_before_allocate_window_only=True,kernel_placement_still_refused=True,
   external_prerequisites=['normal HLOS initialized non-secure DDR handoff',
      'exclusive span including complete DMA retirement in the current boot'],
   events=[74,75,76],current_boot_observation_implemented=True,
   current_boot_observation_runtime_verified=False,maximum_smc_calls=18,maximum_mmio_reads=18,
   observation_failure_event=76,preparation_summary_v1=True,
   observation_headers_sha256={name:sha(ws/'BootShim'/name) for name in headers},journal_max_success_rows=49,journal_min_spare_rows=1,source_sha256={rel:sha(ws/PKG/rel) for rel in files},
   inf_sha256=sha(inf),context_sha256=sha(context),
   timer_sha256=sha(timer),timer_inf_sha256=sha(tinf),loader_sha256=sha(loader),loader_inf_sha256=sha(linf),journal_sha256=sha(journal))

# Exact reviewed additions introducing the read-only preflight; the old check
# and publisher bodies are byte-identical. Do not relax other pinned inputs.
ADDITIVE_SOURCES={
 'uefi-pbam00/Platforms/OPPO/pbam00Pkg/Library/MemoryMapLib/OwnedRam.c':(
  '66295edefc202459b97365cdb138a11933012a86cc53b0514a495f28e837e726',
  'cee3d6c21ddad5121baa04114c59646817c9542792073fe40403787e43d426dc'),
 'uefi-pbam00/Platforms/OPPO/pbam00Pkg/Library/MemoryMapLib/OwnedRam.h':(
  '7c5151de72afeed5e2a7ca453a49b29c5212938f63502ebceb61a9cbe28d923b',
  '112db013150c6a11a21189682ec9602726f33a772b70e82a1d767e6e21b9d24b')}
def reviewed_additions(baseline,output):
 result={}
 for name,(before,after) in ADDITIVE_SOURCES.items():
  archived=Path(baseline)/'sources'/name;current=ROOT/name
  assert sha(archived)==before and sha(current)==after,name
  patch=''.join(difflib.unified_diff(archived.read_text().splitlines(True),
    current.read_text().splitlines(True),fromfile='archived/'+name,tofile='current/'+name))
  assert not any(line.startswith('-') and not line.startswith('---') for line in patch.splitlines())
  dest=Path(output)/(Path(name).name+'.additive.patch');dest.write_text(patch)
  result[name]=dict(before=before,after=after,patch_sha256=sha(dest))
 return result
