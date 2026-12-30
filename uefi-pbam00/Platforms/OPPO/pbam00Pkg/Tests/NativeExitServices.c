/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * DEBUG successful-EBS-return gate for the actual pinned Mu timer/CPU path.
 * No XNU payload, RAM grant, controller shutdown, cleanup or rollback claim.
 * Unlike an EBS event, the commit below executes ONLY after real EBS returns.
 * Never returns to the DXE dispatcher after calling EBS (even on failure).
 */
#if !defined(PBAM_NATIVE_EXIT_SERVICES) || defined(MDEPKG_NDEBUG)
#error Explicit guarded native EBS DEBUG profile only
#endif
#include <PiDxe.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/Timer.h>
#include <Library/BaseLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include "../Sec/BoardLayout.h"
#include "../Sec/DebugJournalDescriptor.h"
#include "../Library/MemoryMapLib/PbamTimerCpuReady.h"
#include "NativeExitServicesJournal.h"
static EFI_GUID mReadyGuid=PBAM_TIMER_CPU_READY_GUID;
static BOOLEAN mAttempted;
/* Named noinline terminal is also a debugger observation boundary. No service
 * calls, interrupts reopened, guard pet/rearm or recursive DXE return. */
__attribute__((noinline,noreturn)) VOID PbamNativeEbsStop(VOID){
 __asm__ volatile("msr daifset,#15\n isb":::"memory");
 for(;;)__asm__ volatile("wfe":::"memory");
}
static UINT64 daif(VOID){UINT64 v;__asm__ volatile("mrs %0,daif":"=r"(v));return v;}
static BOOLEAN page(UINTN p,UINT64 attr,BOOLEAN write){
 UINT64 v;
 if(write)__asm__ volatile("at s1e1w,%0"::"r"(p):"memory");
 else __asm__ volatile("at s1e1r,%0"::"r"(p):"memory");
 __asm__ volatile("isb\n mrs %0,par_el1":"=r"(v)::"memory");
 return !(v&1) && (v&0x0000fffffffff000ULL)==p && (v>>56)==attr;
}
static BOOLEAN ordinary(UINTN start,UINTN bytes){
 if(!bytes || start<SEC_ARENA_BASE || start+bytes<start || start+bytes>SEC_TOP)return FALSE;
 for(UINTN at=start&~0xfffULL;at<start+bytes;at+=4096)
  if(!page(at,0xff,FALSE))return FALSE;
 return TRUE;
}
/* This is retention in the CURRENT already-owned32MiB UEFI arena, not a claim
 * about additional PBAM00 RAM. Only ordinary existing EFI descriptors count. */
static BOOLEAN covered(CONST VOID *map,UINTN bytes,UINTN stride,UINTN start,UINTN length,BOOLEAN code){
 if(!ordinary(start,length))return FALSE;
 UINTN end=start+length,at=start;
 while(at<end){
  UINTN next=at;
  for(UINTN i=0;i<bytes;i+=stride){
   CONST EFI_MEMORY_DESCRIPTOR *d=(CONST VOID *)((CONST UINT8 *)map+i);
   UINT64 size=d->NumberOfPages<<12;
   if(d->NumberOfPages>MAX_UINT64/4096 || d->PhysicalStart+size<d->PhysicalStart)return FALSE;
   BOOLEAN type=code?(d->Type==EfiBootServicesCode):
    (d->Type==EfiBootServicesCode || d->Type==EfiBootServicesData ||
     d->Type==EfiRuntimeServicesCode || d->Type==EfiRuntimeServicesData);
   if(type && d->PhysicalStart<=at && at<d->PhysicalStart+size){
    UINT64 top=d->PhysicalStart+size;next=(UINTN)(top<end?top:end);break;
   }
  }
  if(next==at)return FALSE;
  at=next;
 }
 return TRUE;
}
static EFI_STATUS fail(UINTN slot,UINT32 nonce,UINT32 phase,EFI_STATUS status,UINT32 attempts){
 unsigned w[5]={phase,(unsigned)status,(unsigned)(status>>32),attempts,0};
 (VOID)native_ebs_emit((volatile unsigned *)slot,4096,w,PBAM_EBS_FAIL,nonce);
 return status;
}
static UINT32 load(UINTN address){UINT32 v=*(CONST volatile UINT32 *)address;__asm__ volatile("dsb sy":::"memory");return v;}
EFI_STATUS EFIAPI PbamNativeExitServices(EFI_HANDLE image,EFI_SYSTEM_TABLE *st){
 if(mAttempted || !image || !st || !st->BootServices || st->BootServices!=gBS)return EFI_UNSUPPORTED;
 mAttempted=TRUE;
 UINT64 el;__asm__ volatile("mrs %0,CurrentEL":"=r"(el));if(el!=4)return EFI_UNSUPPORTED;
 volatile unsigned *log=(volatile unsigned *)(UINTN)BOARD_LOG;unsigned long long location=0;
 if(!journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&location) || !page((UINTN)location,0,TRUE) ||
    !native_ebs_ready((CONST volatile unsigned *)(UINTN)location,4096,log[6]))return EFI_NOT_READY;
 UINTN slot=(UINTN)location;UINT32 nonce=log[6];
 EFI_BOOT_SERVICES *bs=st->BootServices;
 EFI_LOADED_IMAGE_PROTOCOL *loaded=NULL;PbamTimerCpuReady *ready=NULL;EFI_TIMER_ARCH_PROTOCOL *timer=NULL;
 EFI_STATUS status=bs->HandleProtocol(image,&gEfiLoadedImageProtocolGuid,(VOID **)&loaded);
 if(EFI_ERROR(status) || !loaded || !loaded->ImageBase || !loaded->ImageSize)
  return fail(slot,nonce,1,EFI_NOT_FOUND,0);
 status=bs->LocateProtocol(&mReadyGuid,NULL,(VOID **)&ready);
 if(EFI_ERROR(status) || !ready || ready->revision!=PBAM_TIMER_CPU_READY_REVISION || !ready->Inspect)
  return fail(slot,nonce,1,EFI_NOT_FOUND,0);
 status=bs->LocateProtocol(&gEfiTimerArchProtocolGuid,NULL,(VOID **)&timer);
 if(EFI_ERROR(status) || !timer)return fail(slot,nonce,1,EFI_NOT_FOUND,0);
 PbamTimerObservation before={0};status=ready->Inspect(ready,&before);
 if(EFI_ERROR(status) || before.error || !before.activated || before.period_100ns!=10000 ||
    before.pmr!=0x90 || before.priority!=0x80 || before.irqs!=before.notifications ||
    before.irqs>MAX_UINT32 || before.notifications>MAX_UINT32)
  return fail(slot,nonce,1,EFI_DEVICE_ERROR,0);
 UINTN map_bytes=0,key=0,stride=0;UINT32 version=0;
 status=bs->GetMemoryMap(&map_bytes,NULL,&key,&stride,&version);
 if(status!=EFI_BUFFER_TOO_SMALL || stride<sizeof(EFI_MEMORY_DESCRIPTOR) ||
    map_bytes<stride || map_bytes>0x100000 || stride>4096)
  return fail(slot,nonce,1,EFI_COMPROMISED_DATA,0);
 UINTN capacity=map_bytes+32*stride;VOID *map=NULL;
 status=bs->AllocatePool(EfiBootServicesData,capacity,&map);
 if(EFI_ERROR(status) || !map)return fail(slot,nonce,1,EFI_OUT_OF_RESOURCES,0);
 /* All allocation/protocol work ends here. A rejected MapKey may be refreshed
  * ONCE, exactly as supported by the upstream loader. No service restart,
  * protocol inspection, allocation, or timer rearm occurs after an EBS call. */
 UINT32 attempts=0,first_error=0;
 for(UINT32 attempt=0;attempt<2;attempt++){
  map_bytes=capacity;status=bs->GetMemoryMap(&map_bytes,map,&key,&stride,&version);
  if(EFI_ERROR(status) || !map_bytes || stride<sizeof(EFI_MEMORY_DESCRIPTOR) ||
     stride>4096 || map_bytes>capacity || map_bytes%stride || version!=EFI_MEMORY_DESCRIPTOR_VERSION){
   (VOID)fail(slot,nonce,attempt?2:1,EFI_COMPROMISED_DATA,attempts);PbamNativeEbsStop();
  }
  UINTN sp;__asm__ volatile("mov %0,sp":"=r"(sp));
  UINTN image_base=(UINTN)loaded->ImageBase,image_bytes=(UINTN)loaded->ImageSize;
  if(sp<SEC_TOP-SEC_STACK_SIZE || sp>=SEC_TOP ||
     !covered(map,map_bytes,stride,image_base,image_bytes,TRUE) ||
     (UINTN)PbamNativeExitServices<image_base || (UINTN)PbamNativeExitServices-image_base>=image_bytes ||
     !covered(map,map_bytes,stride,SEC_TOP-SEC_STACK_SIZE,SEC_STACK_SIZE,FALSE) ||
     !covered(map,map_bytes,stride,(UINTN)st,sizeof(*st),FALSE) ||
     !covered(map,map_bytes,stride,(UINTN)bs,sizeof(*bs),FALSE) ||
     !covered(map,map_bytes,stride,(UINTN)map,capacity,FALSE)){
   (VOID)fail(slot,nonce,attempt?2:1,EFI_COMPROMISED_DATA,attempts);PbamNativeEbsStop();
  }
  if(!attempt){
   unsigned w[5]={(unsigned)before.irqs,(unsigned)before.notifications,10000,(unsigned)key,(unsigned)((UINT64)key>>32)};
   if(!native_ebs_emit((volatile unsigned *)slot,4096,w,PBAM_EBS_PRE,nonce))PbamNativeEbsStop();
  }
  attempts++;
#ifdef PBAM_NATIVE_EBS_STALE_KEY
  /* Explicit diagnostic-only negative fixture, never default/Release. The
   * second key is the genuine fresh map key. No guessed effect is retried. */
  if(!attempt)key^=1;
#endif
  status=bs->ExitBootServices(image,key);
  if(status==EFI_SUCCESS)break;
  if(!attempt && status==EFI_INVALID_PARAMETER){first_error=2;continue;}
  (VOID)fail(slot,nonce,2,status,attempts);PbamNativeEbsStop();
 }
 if(status!=EFI_SUCCESS){(VOID)fail(slot,nonce,2,status,attempts);PbamNativeEbsStop();}
 /* ACTUAL return boundary, no Boot Services/protocol calls below this line.
  * Existing image+stack+tables remain retained; no allocator/OS ran between
  * this return and the terminal commit. Do not use the dead native backend. */
 UINT32 zero=0;
 for(UINTN i=0;i<sizeof(*bs);i++)zero|=((CONST volatile UINT8 *)bs)[i];
 UINT64 mask=daif();
 if(st->BootServices || zero || mask!=0x3c0 ||
    !ordinary((UINTN)PbamNativeExitServices,4) ||
    !ordinary(SEC_TOP-SEC_STACK_SIZE,SEC_STACK_SIZE) ||
    !page(slot,0,TRUE) || !page(0xb000000,0,FALSE) || !page(0xb002000,0,FALSE)){
  (VOID)fail(slot,nonce,2,EFI_DEVICE_ERROR,attempts);PbamNativeEbsStop();
 }
 unsigned w[5]={attempts,first_error,1,1,(unsigned)mask};
 if(!native_ebs_emit((volatile unsigned *)slot,4096,w,PBAM_EBS_RETURN,nonce))PbamNativeEbsStop();
 UINT64 ctl;__asm__ volatile("mrs %0,cntv_ctl_el0":"=r"(ctl));
 static CONST UINT32 inherited[11]={255,0,0,0,0,1024,256,0,0,2,0};
 UINT32 active=0;BOOLEAN good=TRUE;
 for(UINTN i=0;i<11;i++){
  if(load(0xb000100+4*i)!=inherited[i])good=FALSE;
  active|=load(0xb000300+4*i);
 }
 UINT32 enable=load(0xb000100),pending=load(0xb000200),pmr=load(0xb002004),priority=load(0xb000414)&255;
 if((ctl&~4ULL)!=2 || active || !good || (pending&(1u<<20)) || pmr!=0x90 || priority!=0x80){
  (VOID)fail(slot,nonce,3,EFI_DEVICE_ERROR,attempts);PbamNativeEbsStop();
 }
 w[0]=(unsigned)ctl;w[1]=enable;w[2]=pending;w[3]=active;w[4]=pmr|(priority<<8);
 (VOID)native_ebs_emit((volatile unsigned *)slot,4096,w,PBAM_EBS_POST,nonce);
 PbamNativeEbsStop();
}
