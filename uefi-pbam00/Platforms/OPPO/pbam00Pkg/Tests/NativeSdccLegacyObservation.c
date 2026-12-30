/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Single-use native DEBUG legacy SDCC observation. No reset/clock/DMA/guard writes,
 * EBS, XNU, RAM import or automatic retries. Bus aborts may not return.
 */
#if !defined(PBAM_NATIVE_SDCC_LEGACY_SNAPSHOT) || defined(MDEPKG_NDEBUG)
#error Explicit native DEBUG SDCC_LEGACY observation only
#endif
#include <PiDxe.h>
#include <Guid/FdtHob.h>
#include <Library/HobLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include "../Sec/BoardLayout.h"
#include "../Sec/DebugJournalDescriptor.h"
#include "../Library/MemoryMapLib/SdccLegacyObservationMapping.h"
#include "../Library/MemoryMapLib/ReadOnlySdccLegacyMu.h"
#include "../Library/MemoryMapLib/PbamTimerCpuReady.h"
#include "NativeSdccLegacyJournal.h"
static BOOLEAN mAttempted;
static UINT64 ReadPar(UINTN va,BOOLEAN write) {
 UINT64 par;
 if(write)__asm__ volatile("at s1e1w,%0"::"r"(va):"memory");
 else __asm__ volatile("at s1e1r,%0"::"r"(va):"memory");
 __asm__ volatile("isb\n mrs %0,par_el1":"=r"(par)::"memory");return par;
}
static BOOLEAN IdentityPage(UINTN page,UINT64 attr,BOOLEAN write) {
 UINT64 p=ReadPar(page,write);
 return !(p&1) && (p&0x0000fffffffff000ULL)==page && (p>>56)==attr;
}
static BOOLEAN OwnedBounds(CONST VOID **dt,UINTN *bytes,UINTN *top) {
 EFI_HOB_HANDOFF_INFO_TABLE *hit=GetHobList();
 UINTN start=(UINTN)hit;
 if((start&7) || start<SEC_ARENA_BASE || start>SEC_TOP-SEC_STACK_SIZE-sizeof(*hit))return FALSE;
 for(UINTN page=start&~0xfffULL;page<=((start+sizeof(*hit)-1)&~0xfffULL);page+=4096)
  if(!IdentityPage(page,0xff,FALSE))return FALSE;
 if(hit->Header.HobType!=EFI_HOB_TYPE_HANDOFF || hit->Header.HobLength!=sizeof(*hit) ||
    hit->Version!=EFI_HOB_HANDOFF_TABLE_VERSION || hit->EfiMemoryBottom!=SEC_ARENA_BASE ||
    hit->EfiMemoryTop!=SEC_TOP)return FALSE;
 /* Original Mu CoreInitializeGcdServices uses AllocateCopyPool to relocate
  * the HOB bytes without rebasing PHIT's original physical addresses. Treat
  * EfiEndOfHobList as a bounded OFFSET from EfiMemoryBottom, never as a pointer
  * into the relocated buffer. This is not permission to scan arbitrary RAM. */
 UINTN original_end=(UINTN)hit->EfiEndOfHobList;
 if(original_end<SEC_ARENA_BASE+sizeof(*hit) || original_end>SEC_ARENA_BASE+0x100000-8 ||
    (original_end&7) || hit->EfiFreeMemoryBottom!=original_end+8 ||
    hit->EfiFreeMemoryTop<hit->EfiFreeMemoryBottom || hit->EfiFreeMemoryTop>SEC_TOP-SEC_STACK_SIZE)return FALSE;
 UINTN end=start+(original_end-SEC_ARENA_BASE);
 if(end<start || end>SEC_TOP-SEC_STACK_SIZE-8)return FALSE;
 for(UINTN page=start&~0xfffULL;page<=((end+7)&~0xfffULL);page+=4096)
  if(!IdentityPage(page,0xff,FALSE))return FALSE;
 unsigned ram=0,fdt=0;UINTN copy=0;
 for(UINTN at=(UINTN)hit;;){
  EFI_HOB_GENERIC_HEADER *h=(VOID *)at;
  if(h->HobLength<sizeof(*h) || (h->HobLength&7) || at+h->HobLength<at || at+h->HobLength>end+8)return FALSE;
  if(h->HobType==EFI_HOB_TYPE_END_OF_HOB_LIST){if(at!=end || h->HobLength!=8)return FALSE;break;}
  if(h->HobType==EFI_HOB_TYPE_RESOURCE_DESCRIPTOR){
   if(h->HobLength!=sizeof(EFI_HOB_RESOURCE_DESCRIPTOR))return FALSE;
   EFI_HOB_RESOURCE_DESCRIPTOR *r=(VOID *)h;
   if(r->ResourceType==EFI_RESOURCE_SYSTEM_MEMORY){
    UINT64 required=EFI_RESOURCE_ATTRIBUTE_PRESENT|EFI_RESOURCE_ATTRIBUTE_INITIALIZED|EFI_RESOURCE_ATTRIBUTE_TESTED|EFI_RESOURCE_ATTRIBUTE_WRITE_BACK_CACHEABLE;
    if(++ram!=1 || r->PhysicalStart!=SEC_ARENA_BASE || r->ResourceLength!=SEC_ARENA_SIZE ||
       (r->ResourceAttribute&required)!=required)return FALSE;
   }
  }else if(h->HobType==EFI_HOB_TYPE_GUID_EXTENSION){
   if(h->HobLength<sizeof(EFI_HOB_GUID_TYPE))return FALSE;
   EFI_HOB_GUID_TYPE *g=(VOID *)h;
   if(CompareGuid(&g->Name,&gFdtHobGuid)){
    if(++fdt!=1 || GET_GUID_HOB_DATA_SIZE(g)!=sizeof(UINT64))return FALSE;
    copy=(UINTN)*(CONST UINT64 *)GET_GUID_HOB_DATA(g);
   }
  }
  at+=h->HobLength;
 }
 if(ram!=1 || fdt!=1 || (copy&4095) || copy<=end+8 || copy>=SEC_TOP-SEC_STACK_SIZE ||
    !IdentityPage(copy,0xff,FALSE))return FALSE;
 CONST UINT32 *p=(CONST VOID *)copy;
 UINTN n=SwapBytes32(p[1]);
 if(p[0]!=0xedfe0dd0 || n<40 || n>SIZE_2MB ||
    copy!=SEC_TOP-SEC_STACK_SIZE-EFI_PAGES_TO_SIZE(EFI_SIZE_TO_PAGES(n)))return FALSE;
 unsigned allocation=0;
 for(UINTN at=(UINTN)hit;at<end;){
  EFI_HOB_GENERIC_HEADER *h=(VOID *)at;
  if(h->HobType==EFI_HOB_TYPE_MEMORY_ALLOCATION){
   if(h->HobLength<sizeof(EFI_HOB_MEMORY_ALLOCATION))return FALSE;
   EFI_HOB_MEMORY_ALLOCATION *a=(VOID *)h;
   if(a->AllocDescriptor.MemoryBaseAddress==copy){
    if(++allocation!=1 || a->AllocDescriptor.MemoryType!=EfiBootServicesData ||
       a->AllocDescriptor.MemoryLength!=EFI_PAGES_TO_SIZE(EFI_SIZE_TO_PAGES(n)))return FALSE;
   }
  }
  at+=h->HobLength;
 }
 if(allocation!=1)return FALSE;
 for(UINTN page=copy;page<copy+EFI_PAGES_TO_SIZE(EFI_SIZE_TO_PAGES(n));page+=4096)
  if(!IdentityPage(page,0xff,FALSE))return FALSE;
 *dt=(CONST VOID *)copy;*bytes=n;*top=copy;return TRUE;
}
typedef struct {unsigned reads;UINT64 daif;} SDCC_LEGACY_IO;
static BOOLEAN CpuReady(SDCC_LEGACY_IO *io) {
 UINT64 el,mask,hz,mpidr,sctlr;
 __asm__ volatile("mrs %0,CurrentEL":"=r"(el));if(el!=4)return FALSE;
 __asm__ volatile("mrs %0,daif":"=r"(mask));
 __asm__ volatile("mrs %0,cntfrq_el0":"=r"(hz));
 __asm__ volatile("mrs %0,mpidr_el1":"=r"(mpidr));
 __asm__ volatile("mrs %0,sctlr_el1":"=r"(sctlr));
 return mask==io->daif && hz==19200000 && !(mpidr&0xff00ffffffULL) && (sctlr&0x1005)==0x1005;
}
__attribute__((noinline)) static int NativeRead(void *context,unsigned long long address,unsigned *value) {
 static const UINTN allowed[4]={0x07824078,0x0782402c,0x07824034,0x07824030};
 SDCC_LEGACY_IO *io=context;
 if(!value || io->reads>=8 || address!=allowed[io->reads%4] || !CpuReady(io) ||
    !IdentityPage(0x07824000,0,FALSE) || !(ReadPar(0x07824000,TRUE)&1))return 0;
 /* Exact aligned read; no register write/ack/reset and no pixel/image readback. */
 __asm__ volatile("dsb sy":::"memory");
 *value=*(CONST volatile UINT32 *)(UINTN)address;
 __asm__ volatile("dsb sy":::"memory");io->reads++;return 1;
}
static EFI_STATUS Fail(UINTN slot,unsigned nonce,unsigned phase,EFI_STATUS status) {
 unsigned data[5]={phase,(unsigned)status,(unsigned)(status>>32),0,0};
 (VOID)native_sdcc_legacy_emit((volatile unsigned *)slot,4096,data,PBAM_SDCC_LEGACY_FAIL,nonce);return status;
}
EFI_STATUS EFIAPI PbamNativeSdccLegacyObservation(EFI_HANDLE Image,EFI_SYSTEM_TABLE *st) {
 if(mAttempted || !Image || !st || st->BootServices!=gBS)return EFI_UNSUPPORTED;
 mAttempted=TRUE;
 UINT64 el;__asm__ volatile("mrs %0,CurrentEL":"=r"(el));if(el!=4)return EFI_UNSUPPORTED;
 volatile unsigned *log=(VOID *)(UINTN)BOARD_LOG;unsigned long long location=0;
 if(!journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&location) ||
    !IdentityPage((UINTN)location,0,TRUE) ||
    !native_sdcc_legacy_ready((CONST volatile unsigned *)(UINTN)location,4096,log[6]))return EFI_NOT_READY;
 UINTN slot=(UINTN)location;unsigned nonce=log[6];
 CONST VOID *dt;UINTN bytes,top;
 if(!OwnedBounds(&dt,&bytes,&top) || !PbamSdccLegacySelect(dt,(unsigned)bytes) ||
    !PbamInspectSdccLegacyObservationPage(SEC_ARENA_BASE,top))return Fail(slot,nonce,1,EFI_COMPROMISED_DATA);
 EFI_GUID guid=PBAM_TIMER_CPU_READY_GUID;PbamTimerCpuReady *ready=NULL;PbamTimerObservation before={0};
 EFI_STATUS status=gBS->LocateProtocol(&guid,NULL,(VOID **)&ready);
 if(EFI_ERROR(status) || !ready || ready->revision!=PBAM_TIMER_CPU_READY_REVISION || !ready->Inspect ||
    EFI_ERROR(ready->Inspect(ready,&before)) || before.error || !before.activated ||
    before.period_100ns!=10000 || before.irqs!=before.notifications)return Fail(slot,nonce,2,EFI_NOT_READY);
 SDCC_LEGACY_IO io={0,0};__asm__ volatile("mrs %0,daif":"=r"(io.daif));
 if(!CpuReady(&io))return Fail(slot,nonce,2,EFI_UNSUPPORTED);
 unsigned intent[5]={1,8,0x07824000,4096,0};
 if(!native_sdcc_legacy_emit((volatile unsigned *)slot,4096,intent,PBAM_SDCC_LEGACY_INTENT,nonce))return EFI_DEVICE_ERROR;
 PbamSdccLegacySample sample;int result=PbamSdccLegacySnapshot(dt,(unsigned)bytes,NativeRead,&io,&sample);
 unsigned first[5]={sample.frames[0].core_mode,sample.frames[0].data_ctl,sample.frames[0].status,sample.frames[0].data_count,sample.read_mask};
 unsigned second[5]={sample.frames[1].core_mode,sample.frames[1].data_ctl,sample.frames[1].status,sample.frames[1].data_count,
                    ((unsigned)result&0xffffu)|(sample.flags<<16)};
 if(!native_sdcc_legacy_emit((volatile unsigned *)slot,4096,first,PBAM_SDCC_LEGACY_FRAME0,nonce) ||
    !native_sdcc_legacy_emit((volatile unsigned *)slot,4096,second,PBAM_SDCC_LEGACY_FRAME1,nonce))return EFI_DEVICE_ERROR;
 /* Positive only means selector/sample completion. It grants no memory and
  * does not prove storage bus/DML/BAM/ADM inactivity or future quiescence. */
 return result==PBAM_SDCC_LEGACY_OK && io.reads==8 && CpuReady(&io)?EFI_SUCCESS:EFI_DEVICE_ERROR;
}
