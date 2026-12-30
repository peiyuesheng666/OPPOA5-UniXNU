/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Distinct guarded DEBUG periodic TimerArch/DXE-event test. Not EBS/XNU.
 * No guard reset, no CPU-priority restoration through Boot Services, no raw
 * register write and no extra interrupt controller provider here.
 */
#if !defined(PBAM_NATIVE_PERIODIC_TIMER) || defined(MDEPKG_NDEBUG)
#error Explicit native periodic timer DEBUG profile only
#endif
#include <PiDxe.h>
#include <Protocol/Timer.h>
#include <Library/BaseLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include "../Sec/BoardLayout.h"
#include "../Sec/DebugJournalDescriptor.h"
#include "../Library/MemoryMapLib/PbamTimerCpuReady.h"
#include "NativePeriodicTimerJournal.h"
static EFI_GUID mReadyGuid=PBAM_TIMER_CPU_READY_GUID;
static volatile UINT32 mEvents;
static BOOLEAN mAttempted;
static UINT64 count(VOID){UINT64 v;__asm__ volatile("isb\n mrs %0,cntvct_el0":"=r"(v)::"memory");return v;}
static VOID EFIAPI event_tick(EFI_EVENT event,VOID *context){
 (void)event;if(context!=(VOID *)&mEvents)return;
 mEvents++;
}
static BOOLEAN slot_accessible(UINTN slot){
 UINT64 p;__asm__ volatile("at s1e1w,%1\n isb\n mrs %0,par_el1":"=r"(p):"r"(slot):"memory");
 return !(p&1) && (p&0x0000fffffffff000ULL)==slot && !(p>>56);
}
static EFI_STATUS emit_failure(UINTN slot,unsigned nonce,unsigned phase,EFI_STATUS status){
 unsigned w[5]={phase,(unsigned)status,(unsigned)(status>>32),mEvents,0};
 (VOID)native_periodic_emit((volatile unsigned *)slot,4096,w,PBAM_PERIODIC_FAIL,nonce);return status;
}
EFI_STATUS EFIAPI PbamNativePeriodicTimer(EFI_SYSTEM_TABLE *st){
 if(mAttempted || !st || st->BootServices!=gBS)return EFI_UNSUPPORTED;
 mAttempted=TRUE;
 volatile unsigned *log=(volatile unsigned *)(UINTN)BOARD_LOG;unsigned long long location=0;
 if(!journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&location) || !slot_accessible((UINTN)location) ||
    !native_periodic_ready((CONST volatile unsigned *)(UINTN)location,4096,log[6]))return EFI_NOT_READY;
 UINTN slot=(UINTN)location;unsigned nonce=log[6];
 EFI_TIMER_ARCH_PROTOCOL *timer=NULL;PbamTimerCpuReady *ready=NULL;
 EFI_STATUS status=gBS->LocateProtocol(&mReadyGuid,NULL,(VOID **)&ready);
 if(EFI_ERROR(status) || !ready || ready->revision!=PBAM_TIMER_CPU_READY_REVISION || !ready->Inspect)
  return emit_failure(slot,nonce,1,EFI_NOT_FOUND);
 status=gBS->LocateProtocol(&gEfiTimerArchProtocolGuid,NULL,(VOID **)&timer);
 if(EFI_ERROR(status) || !timer)return emit_failure(slot,nonce,1,EFI_NOT_FOUND);
 PbamTimerObservation before={0},after={0},stopped={0};
 status=ready->Inspect(ready,&before);
 if(EFI_ERROR(status) || before.period_100ns!=10000 || before.error || !before.activated || before.pmr!=0x90 || before.priority!=0x80)
  return emit_failure(slot,nonce,1,EFI_DEVICE_ERROR);
 if(before.irqs>MAX_UINT32 || before.notifications>MAX_UINT32)return emit_failure(slot,nonce,1,EFI_BAD_BUFFER_SIZE);
 unsigned w[5]={(unsigned)before.irqs,(unsigned)before.notifications,(unsigned)before.period_100ns,before.pmr|(before.priority<<8),(unsigned)before.ctl};
 if(!native_periodic_emit((volatile unsigned *)slot,4096,w,PBAM_PERIODIC_PRE,nonce))return EFI_DEVICE_ERROR;
 EFI_EVENT event=NULL;
 status=gBS->CreateEvent(EVT_TIMER|EVT_NOTIFY_SIGNAL,TPL_CALLBACK,event_tick,(VOID *)&mEvents,&event);
 if(EFI_ERROR(status) || !event)return emit_failure(slot,nonce,2,EFI_DEVICE_ERROR);
 status=gBS->SetTimer(event,TimerPeriodic,20000);
 if(EFI_ERROR(status))return emit_failure(slot,nonce,2,status);
 UINT64 start=count(),limit=start+1920000; /*100ms bounded observed-counter window. */
 if(limit<start)return emit_failure(slot,nonce,2,EFI_BAD_BUFFER_SIZE);
 /* Inspect is a diagnostic MMIO snapshot, not the event dispatcher. Polling it
  * on every iteration can dominate a debugger-backed observation and prevent
  * the original Core timer/event path from running. Keep the bounded counter
  * loop and natural IRQ delivery intact, but sample at a fixed sparse cadence;
  * take a final snapshot before cancellation. */
 UINT32 polls=0;
 do {
  if((polls++ & 0x3ffu)==0){
   status=ready->Inspect(ready,&after);
   if(EFI_ERROR(status))return emit_failure(slot,nonce,2,status);
   if(after.irqs>=before.irqs+8 && after.notifications>=before.notifications+8 && mEvents>=3)break;
  }
 }while(count()<limit);
 status=ready->Inspect(ready,&after);
 if(EFI_ERROR(status))return emit_failure(slot,nonce,2,status);
 UINT64 elapsed=count()-start;
 status=gBS->SetTimer(event,TimerCancel,0);
 if(EFI_ERROR(status))return emit_failure(slot,nonce,2,status);
 status=gBS->CloseEvent(event);
 if(EFI_ERROR(status))return emit_failure(slot,nonce,2,status);
 if(after.irqs>MAX_UINT32 || after.notifications>MAX_UINT32 || elapsed>MAX_UINT32)return emit_failure(slot,nonce,2,EFI_BAD_BUFFER_SIZE);
 w[0]=(unsigned)after.irqs;w[1]=(unsigned)after.notifications;w[2]=mEvents;w[3]=(unsigned)elapsed;w[4]=(unsigned)after.last_iar;
 if(!native_periodic_emit((volatile unsigned *)slot,4096,w,PBAM_PERIODIC_TICKS,nonce))return EFI_DEVICE_ERROR;
 status=timer->SetTimerPeriod(timer,0);
 if(EFI_ERROR(status))return emit_failure(slot,nonce,3,status);
 status=ready->Inspect(ready,&stopped);
 if(EFI_ERROR(status))return emit_failure(slot,nonce,3,status);
 UINT64 actual_period=1;status=timer->GetTimerPeriod(timer,&actual_period);
 unsigned error=EFI_ERROR(status) || actual_period || stopped.period_100ns || stopped.error ||
  after.irqs<before.irqs+8 || after.notifications<before.notifications+8 || mEvents<3 || after.last_iar!=20 ||
  after.notifications!=after.irqs || !after.last_elr || (after.last_elr&3) || (after.last_spsr&0x3bf)!=0x305 ||
  (stopped.ctl&~4ULL)!=2 || stopped.enable!=255 || (stopped.pending&(1u<<20)) || stopped.active ||
  stopped.pmr!=0x90 || stopped.priority!=0x80 || elapsed>1920000;
 w[0]=error;w[1]=(unsigned)stopped.ctl;w[2]=stopped.enable;w[3]=stopped.pending;w[4]=stopped.pmr|(stopped.priority<<8);
 if(!native_periodic_emit((volatile unsigned *)slot,4096,w,PBAM_PERIODIC_POST,nonce))return EFI_DEVICE_ERROR;
 /* Deliberately keep PMR90/priority80/hook/map. No claim of original state
  * restoration or EBS. The already-armed external test guard ends this boot. */
 return error?EFI_DEVICE_ERROR:EFI_SUCCESS;
}
