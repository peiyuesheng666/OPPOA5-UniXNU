"""Explicit QEMU-only 8792 ABI and real CPU/Timer preparation; never phone."""
from pathlib import Path
import hashlib,difflib,shutil
from stage_guard_epoch_profile import ROOT,PKG
from stage_xnu8792_boot_abi import stage as abi_stage
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def stage_abi(ws):
 ws=Path(ws).resolve()
 assert ws.is_relative_to(Path('/root/pbam00-build'))
 folder=ws/'DarwinBootPkg/Driver'
 result=abi_stage(folder)
 header=ROOT/'uefi-pbam00'/PKG/'Drivers/HandoffDxe/Xnu8792BootArgs.h'
 shutil.copy2(header,folder/header.name)
 inf=folder/'DarwinBoot.inf'
 # head stage will append the one BuildOptions section; carry forced include
 # there to avoid ambiguous repeated build-option assignment.
 return dict(simulation_only=True,phone_eligible=False,producer=result,header_sha256=sha(header))
def stage_services(ws):
 ws=Path(ws).resolve();assert ws.is_relative_to(Path('/root/pbam00-build'))
 pkg=ws/PKG
 timer=pkg/'Library/MemoryMapLib/Ppi20TimerNative.c'
 original=timer.read_text();t=original
 assert t.count('unsigned ram=0,fdt=0;')==1
 t=t.replace('unsigned ram=0,fdt=0;','unsigned ram=0,fdt=0,qemu_runs=0;')
 before='    if(++ram!=1 || r->PhysicalStart!=SEC_ARENA_BASE'
 after="""    /* Exact tested model-only Image partition, not PBAM00 RAM authority. */
    if(r->PhysicalStart==0x1019f000ULL && r->ResourceLength==0x65000ULL) {
     if((qemu_runs&1) || r->ResourceAttribute!=required)return FALSE;
     qemu_runs|=1;
    } else if(r->PhysicalStart==0x10204000ULL && r->ResourceLength==0x2dc8000ULL) {
     if((qemu_runs&2) || r->ResourceAttribute!=required)return FALSE;
     qemu_runs|=2;
    } else if(++ram!=1 || r->PhysicalStart!=SEC_ARENA_BASE"""
 assert t.count(before)==1;t=t.replace(before,after)
 assert t.count(' if(ram!=1 || fdt!=1 ||')==1
 t=t.replace(' if(ram!=1 || fdt!=1 ||',' if(qemu_runs!=3 || ram!=1 || fdt!=1 ||')
 timer.write_text(t)
 patch=''.join(difflib.unified_diff(original.splitlines(True),t.splitlines(True),fromfile='original/Ppi20TimerNative.c',tofile='qemu-only/Ppi20TimerNative.c'))
 (ws/'carrier-model-timer.patch').write_text(patch)
 fdf=pkg/'BoardSec.fdf';t=fdf.read_text()
 services=[PKG+'/Tests/PeriodicCpuDxe/CpuDxe.inf',PKG+'/Drivers/Ppi20TimerDxe/Ppi20TimerDxe.inf']
 marker='APRIORI DXE {\n';assert t.count(marker)==1
 t=t.replace(marker,marker+''.join('  INF '+n+'\n' for n in services));fdf.write_text(t)
 # Model-only IO window uses actual TimerArch; the guard epoch is untouched.
 helper=ROOT/'uefi-pbam00'/PKG/'Tests/CarrierModelTimerWindow.c'
 probe=pkg/'Tests/CarrierFatProbeDxe';loader=ws/'DarwinBootPkg/Driver'
 for folder in [probe,loader]:
  shutil.copy2(helper,folder/helper.name)
  inf=folder/(('CarrierFatProbeDxe' if folder==probe else 'DarwinBoot')+'.inf')
  cfg=inf.read_text()
  cfg=cfg.replace('[Sources]','[Sources]\n  CarrierModelTimerWindow.c',1)
  cfg=cfg.replace('[Protocols]','[Protocols]\n  gEfiTimerArchProtocolGuid',1)
  if folder==probe:
   cfg=cfg.replace('-DPBAM_CARRIER_FAT_PROBE','-DPBAM_QEMU_CARRIER_TIMER_WINDOW -DPBAM_CARRIER_FAT_PROBE',1)
  inf.write_text(cfg)
 c=probe/'CarrierFatProbeDxe.c';text=c.read_text()
 marker='EFI_STATUS EFIAPI CarrierFatProbeEntry('
 assert text.count(marker)==1
 text=text.replace(marker,'EFI_STATUS PbamCarrierModelTimerWindow(UINT64 Period);\n'+marker)
 marker=' EFI_HANDLE *handles=NULL;UINTN count=0;'
 assert text.count(marker)==1
 text=text.replace(marker,marker+'\n Need(19,PbamCarrierModelTimerWindow(0));\n PbamCarrierFatCheckpoint(7,EFI_SUCCESS,NULL,0);')
 c.write_text(text)
 c=loader/'DarwinBoot.c';text=c.read_text()
 marker='STATIC\nEFI_STATUS\nEFIAPI\nBoot ('
 assert text.count(marker)==1
 text=text.replace(marker,'EFI_STATUS PbamCarrierModelTimerWindow(UINT64 Period);\n\n'+marker)
 marker='  for (Attempt = 0; Attempt < 3; Attempt++) {\n    MapSize = Capacity;'
 assert text.count(marker)==1
 text=text.replace(marker,'  Status = PbamCarrierModelTimerWindow(10000);\n  if (EFI_ERROR(Status)) { goto Fail; }\n'+marker)
 c.write_text(text)
 return dict(simulation_only=True,phone_eligible=False,actual_cpu_timer_drivers=True,model_synchronous_io_timer_window=True,timer_window_sha256=sha(helper),timer_topology_local_model_adapter=True,original_timer_sha256=hashlib.sha256(original.encode()).hexdigest(),timer_sha256=sha(timer),patch_sha256=sha(ws/'carrier-model-timer.patch'),services=services)
