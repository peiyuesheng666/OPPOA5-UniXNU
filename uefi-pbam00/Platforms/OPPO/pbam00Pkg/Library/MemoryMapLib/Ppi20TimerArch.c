/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "Ppi20TimerArch.h"
static PbamTimerArch *arch(EFI_TIMER_ARCH_PROTOCOL *p){return (PbamTimerArch *)(void *)p;}
static int live(PbamTimerArch *a){return a && a->attached && !a->fault && !a->exit_seen && !a->service->error;}
static EFI_STATUS fatal(PbamTimerArch *a){a->fault=1;if(a->gate.fault)a->gate.fault(a->gate.opaque);return EFI_DEVICE_ERROR;}
static EFI_STATUS enter(PbamTimerArch *a,uint64_t *saved){
 if(!live(a))return EFI_DEVICE_ERROR;
 if(a->gate.mask(a->gate.opaque,saved))return fatal(a);
 if((*saved&~0xc0ULL)!=0x300)return fatal(a);
 return EFI_SUCCESS;
}
static EFI_STATUS leave(PbamTimerArch *a,uint64_t saved,EFI_STATUS result){
 if(a->service->error || PbamPriorityCheck(&a->service->isolation,a->service->running))return fatal(a);
 if(a->gate.restore(a->gate.opaque,saved))return fatal(a);
 return result;
}
static EFI_STATUS EFIAPI reg_handler(EFI_TIMER_ARCH_PROTOCOL *this,EFI_TIMER_NOTIFY notify){
 if(!this)return EFI_INVALID_PARAMETER;
 PbamTimerArch *a=arch(this);uint64_t saved=0;
 EFI_STATUS rc=enter(a,&saved);if(EFI_ERROR(rc))return rc;
 if(!notify && !a->notify)rc=EFI_INVALID_PARAMETER;
 else if(notify && a->notify)rc=EFI_ALREADY_STARTED;
 else a->notify=notify;
 return leave(a,saved,rc);
}
static EFI_STATUS EFIAPI set_period(EFI_TIMER_ARCH_PROTOCOL *this,UINT64 request){
 if(!this)return EFI_INVALID_PARAMETER;
 PbamTimerArch *a=arch(this);uint64_t saved=0;
 EFI_STATUS rc=enter(a,&saved);if(EFI_ERROR(rc))return rc;
 int status=PbamTimerServiceSetPeriod(a->service,request);
 if(status && status!=SV_ARGUMENT)return fatal(a);
 return leave(a,saved,status==SV_ARGUMENT?EFI_UNSUPPORTED:EFI_SUCCESS);
}
static EFI_STATUS EFIAPI get_period(EFI_TIMER_ARCH_PROTOCOL *this,UINT64 *period){
 if(!this || !period)return EFI_INVALID_PARAMETER;
 PbamTimerArch *a=arch(this);uint64_t saved=0;
 EFI_STATUS rc=enter(a,&saved);if(EFI_ERROR(rc))return rc;
 UINT64 result=a->service->running?a->service->cadence.period_100ns:0;
 rc=leave(a,saved,EFI_SUCCESS);if(!EFI_ERROR(rc))*period=result;
 return rc;
}
static EFI_STATUS EFIAPI soft(EFI_TIMER_ARCH_PROTOCOL *this){
 return this?EFI_UNSUPPORTED:EFI_INVALID_PARAMETER;
}
EFI_STATUS PbamTimerArchAttach(PbamTimerArch *a,PbamTimerService *s,EFI_BOOT_SERVICES *bs,const PbamTimerArchGate *gate){
 if(!a || !s || !bs || !gate || !gate->mask || !gate->restore || !bs->RaiseTPL || !bs->RestoreTPL)return EFI_INVALID_PARAMETER;
 if(a->attached || a->fault || a->exit_seen || a->notify || a->notifications || a->elapsed_100ns)return EFI_ALREADY_STARTED;
 if(s->state!=SV_READY || s->error || s->running || !s->hooked || !s->map_ready)return EFI_NOT_READY;
 a->service=s;a->bs=bs;a->gate=*gate;
 a->protocol.RegisterHandler=reg_handler;a->protocol.SetTimerPeriod=set_period;
 a->protocol.GetTimerPeriod=get_period;a->protocol.GenerateSoftInterrupt=soft;
 a->attached=1;return EFI_SUCCESS;
}
EFI_STATUS PbamTimerArchIrq(PbamTimerArch *a,unsigned kind,EFI_SYSTEM_CONTEXT context){
 if(!a || !context.SystemContextAArch64)return EFI_INVALID_PARAMETER;
 EFI_SYSTEM_CONTEXT_AARCH64 *frame=context.SystemContextAArch64;
 if(!live(a)){frame->SPSR|=0x80;return EFI_DEVICE_ERROR;}
 uint64_t saved=0;
 if(EFI_ERROR(enter(a,&saved)) || saved!=0x3c0){frame->SPSR|=0x80;return fatal(a);}
 EFI_TPL tpl=a->bs->RaiseTPL(TPL_HIGH_LEVEL);
 uint64_t elapsed=0;
 if(PbamTimerServiceIrq(a->service,kind,frame->ELR,frame->SPSR,&elapsed)){
  frame->SPSR|=0x80;return fatal(a);
 }
 EFI_TIMER_NOTIFY notify=a->notify;
 if(notify){
  if(a->notifications==MAX_UINT64 || elapsed>MAX_UINT64-a->elapsed_100ns){frame->SPSR|=0x80;return fatal(a);}
  a->notifications++;a->elapsed_100ns+=elapsed;
  notify(elapsed);
 }
 /* Notify may legitimately call SetPeriod0. No stale cadence is reinstalled.
  * No dispatch-in-progress flag survives RestoreTPL: it can enable I and a
  * genuinely new IRQ may run recursively from a lower-TPL event callback. */
 if(a->fault || a->service->error || PbamPriorityCheck(&a->service->isolation,a->service->running)){
  frame->SPSR|=0x80;return fatal(a);
 }
 a->bs->RestoreTPL(tpl);
 /* RestoreTPL may have run arbitrary event callbacks / nested IRQs. Mask
  * actual I before touching any shared state or returning through ERET. */
 if(a->gate.mask(a->gate.opaque,&saved)) {frame->SPSR|=0x80;return fatal(a);}
 if(a->fault || a->service->error){frame->SPSR|=0x80;return fatal(a);}
 return EFI_SUCCESS;
}
VOID EFIAPI PbamTimerArchExitEvent(EFI_EVENT event,VOID *context){
 (void)event;PbamTimerArch *a=context;if(!a || !a->attached || a->exit_seen)return;
 uint64_t saved=0;
 if(EFI_ERROR(enter(a,&saved)))return;
 if(PbamTimerServiceSetPeriod(a->service,0)){(void)fatal(a);return;}
 a->exit_seen=1;
 /* Isolation must survive the event dispatcher and CoreRestoreTpl. Do not
  * call Close here; real CoreExitBootServices masks I only AFTER events. */
 (void)leave(a,saved,EFI_SUCCESS);
}
