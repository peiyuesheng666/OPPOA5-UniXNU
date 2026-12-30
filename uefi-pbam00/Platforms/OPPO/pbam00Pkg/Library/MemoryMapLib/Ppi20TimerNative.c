/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Board-owned persistent timer backend. Unselected/unpublished DEBUG work.
 * No security/group/distributor/trigger/target or watchdog modifications.
 */
#if !defined(PBAM_NATIVE_PERIODIC_TIMER) || defined(MDEPKG_NDEBUG)
#error Explicit native periodic timer DEBUG profile only
#endif
#include "Ppi20TimerNative.h"
#include "PbamTimerCpuReady.h"
#include "Ppi20TimerMapping.h"
#include "GicObservationMapping.h"
#include "GicStateSnapshot.h"
#include "../../Sec/BoardLayout.h"
#include <Guid/FdtHob.h>
#include <Library/HobLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Protocol/Cpu.h>
#include <Protocol/HardwareInterrupt.h>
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
/* The source gate and SEC reserve/validate the fixed arena before MMU/DXE.
 * Derive table bounds from that actual PHIT/resource/FDT allocation topology,
 * not an arbitrary caller boolean/range. No EBS, allocation/free or lifetime
 * transition is permitted between this check and observation completion. */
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
 if(p[0]!=0xedfe0dd0 || n<40 || n>PBAM_GIC_FDT_MAX_BYTES ||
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

typedef struct {
 PbamTimerService service;PbamTimerArch arch;PBAM_TIMER_MAPPING mapping;
 EFI_CPU_ARCH_PROTOCOL *cpu;EFI_BOOT_SERVICES *bs;
 UINT64 vbar,saved_cval,saved_ctl;
 unsigned attempted,ready,hook_on,hook_off,map_on,map_off;
 unsigned pmr_set,pmr_restore,priority_set,priority_restore;
 uint64_t iar,eoi,enable,disable,clear,cval,ctl;
 EFI_EVENT exit_event;EFI_HANDLE timer_handle,ready_handle;
 PbamTimerCpuReady ready_protocol;EFI_CPU_ENABLE_INTERRUPT shadow_enable;
 unsigned install_stage,validate_attempted,activated,event_attempted,timer_publish_attempted,ready_publish_attempted;
} NATIVE_TIMER;
static NATIVE_TIMER N;
static UINT32 load(UINTN a){UINT32 v=*(CONST volatile UINT32 *)a;__asm__ volatile("dsb sy":::"memory");return v;}
static UINT64 timer_ctl(VOID){UINT64 v;__asm__ volatile("mrs %0,cntv_ctl_el0":"=r"(v));return v;}
static UINT64 count(VOID){UINT64 v;__asm__ volatile("isb\n mrs %0,cntvct_el0":"=r"(v)::"memory");return v;}
static BOOLEAN safe(VOID){
 UINT64 el,daif,mpidr,hz,vbar;
 __asm__ volatile("mrs %0,CurrentEL":"=r"(el));if(el!=4)return FALSE;
 __asm__ volatile("mrs %0,daif":"=r"(daif));__asm__ volatile("mrs %0,mpidr_el1":"=r"(mpidr));
 __asm__ volatile("mrs %0,cntfrq_el0":"=r"(hz));__asm__ volatile("mrs %0,vbar_el1":"=r"(vbar));
 /* Actual Boot Services table is zeroed by successful CoreExitBootServices.
  * Refuse further operations then, rather than pretending map/hook lifetime. */
 return N.ready && N.bs && N.bs->Hdr.Signature==EFI_BOOT_SERVICES_SIGNATURE &&
  daif==0x3c0 && !(mpidr&0xff00ffffffULL) && hz==PBAM_TIMER_HZ && vbar==N.vbar;
}
static BOOLEAN quiet(VOID){
 UINT64 ctl=timer_ctl()&~4ULL;
 return (ctl==0 || ctl==2) && !((load(PBAM_ISO_D+0x100)|load(PBAM_ISO_D+0x200)|load(PBAM_ISO_D+0x300))&PBAM_ISO_BIT);
}
static BOOLEAN isolated(VOID){return load(PBAM_ISO_C+4)==0x90 && (load(PBAM_ISO_D+0x414)&255)==0x80;}
static int cpu(void *opaque,PbamIsoCpu *v){
 if(opaque!=&N || !v || !safe())return -1;
 __asm__ volatile("mrs %0,CurrentEL":"=r"(v->current_el));__asm__ volatile("mrs %0,daif":"=r"(v->daif));
 __asm__ volatile("mrs %0,mpidr_el1":"=r"(v->mpidr));__asm__ volatile("mrs %0,cntfrq_el0":"=r"(v->hz));
 v->ctl=timer_ctl();return 0;
}
static int read32(void *opaque,uint64_t a,uint32_t *v){
 if(opaque!=&N || !v || !safe())return -1;
 static const unsigned priorities[6]={0x400,0x404,0x414,0x4a8,0x4c8,0x520};
 BOOLEAN ok=a==PBAM_ISO_D || a==PBAM_ISO_D+4 || a==PBAM_ISO_D+8 || a==PBAM_ISO_D+0x200 ||
  (a>=PBAM_ISO_D+0x100 && a<=PBAM_ISO_D+0x128 && !(a&3)) ||
  (a>=PBAM_ISO_D+0x300 && a<=PBAM_ISO_D+0x328 && !(a&3)) ||
  a==PBAM_ISO_C || a==PBAM_ISO_C+4 || a==PBAM_ISO_C+8 ||
  a==PBAM_ISO_C+0x14 || a==PBAM_ISO_C+0x18 || a==PBAM_ISO_C+0xfc;
 for(unsigned i=0;i<6;i++)if(a==PBAM_ISO_D+priorities[i])ok=TRUE;
 if(a==PBAM_ISO_C+0xc){
  if(!N.service.in_irq || N.service.token || !N.service.running || !N.service.hooked || !N.mapping.writable_verified)return -1;
  N.iar++;ok=TRUE;
 }
 if(!ok)return -1;
 *v=load((UINTN)a);return 0;
}
static int write32(void *opaque,uint64_t a,uint32_t v){
 if(opaque!=&N || !safe() || !N.service.map_ready || !N.mapping.writable_verified)return -1;
 unsigned state=N.service.state;BOOLEAN ok=FALSE;
 if(a==PBAM_ISO_C+4){
  if(v==0x90 && state==SV_STARTING && !N.pmr_set && !N.pmr_restore && quiet() && load(PBAM_ISO_C+4)==0xf0){N.pmr_set=1;ok=TRUE;}
  if(v==0xf0 && (state==SV_STARTING || state==SV_CLOSING) && N.pmr_set && !N.pmr_restore && quiet()){N.pmr_restore=1;ok=TRUE;}
 }else if(a==PBAM_ISO_D+0x100 && v==PBAM_ISO_BIT){
  if((state==SV_READY || state==SV_RUNNING) && isolated() && quiet() && (timer_ctl()&~4ULL)==2){N.enable++;ok=TRUE;}
 }else if(a==PBAM_ISO_D+0x180 && v==PBAM_ISO_BIT){
  if((state==SV_READY || state==SV_RUNNING || state==SV_CLOSING) && (timer_ctl()&~4ULL)==2){N.disable++;ok=TRUE;}
 }else if(a==PBAM_ISO_D+0x280 && v==PBAM_ISO_BIT){
  if((state==SV_READY || state==SV_RUNNING || state==SV_CLOSING) && (timer_ctl()&~4ULL)==2 &&
     !((load(PBAM_ISO_D+0x100)|load(PBAM_ISO_D+0x300))&PBAM_ISO_BIT)){N.clear++;ok=TRUE;}
 }else if(a==PBAM_ISO_C+0x10 && v==20){
  if(N.service.token==2 && N.service.last_iar==20 && (N.service.in_irq || state==SV_CLOSING) &&
    (timer_ctl()&~4ULL)==2 && !(load(PBAM_ISO_D+0x100)&PBAM_ISO_BIT) && (load(PBAM_ISO_D+0x300)&PBAM_ISO_BIT)){
   N.eoi++;ok=TRUE;
  }
 }
 if(!ok)return -1;
 *(volatile UINT32 *)(UINTN)a=v;__asm__ volatile("dsb sy\n isb":::"memory");return 0;
}
static int write8(void *opaque,uint64_t a,uint8_t v){
 if(opaque!=&N || !safe() || !N.service.map_ready || !N.mapping.writable_verified || a!=PBAM_ISO_D+0x414 || !quiet())return -1;
 unsigned state=N.service.state;BOOLEAN ok=FALSE;
 if(v==0x80 && state==SV_STARTING && N.pmr_set && !N.priority_set && !N.priority_restore &&
    load(PBAM_ISO_C+4)==0x90 && (load(a)&255)==0xa0){N.priority_set=1;ok=TRUE;}
 if(v==0xa0 && (state==SV_STARTING || state==SV_CLOSING) && N.priority_set && !N.priority_restore){N.priority_restore=1;ok=TRUE;}
 if(!ok)return -1;
 *(volatile UINT8 *)(UINTN)a=v;__asm__ volatile("dsb sy\n isb":::"memory");return 0;
}
static int read_sys(void *opaque,unsigned n,uint64_t *v){
 if(opaque!=&N || !v || !safe())return -1;
 switch(n){
 case SV_CNT:*v=count();break;
 case SV_CTL:*v=timer_ctl();break;
 case SV_CVAL:__asm__ volatile("mrs %0,cntv_cval_el0":"=r"(*v));break;
 default:return -1;
 }return 0;
}
static int write_sys(void *opaque,unsigned n,uint64_t v){
 if(opaque!=&N || !safe())return -1;
 unsigned state=N.service.state;
 if(n==SV_CVAL){
  if(state==SV_CLOSING){if(v!=N.saved_cval || !quiet())return -1;}
  else {
   UINT64 now=count();
   if((state!=SV_READY && state!=SV_RUNNING) || !quiet() || !isolated() || v<=now || v-now>PBAM_TIMER_HZ)return -1;
  }
  N.cval++;__asm__ volatile("msr cntv_cval_el0,%0\n isb"::"r"(v):"memory");
 }else if(n==SV_CTL){
  if(v==1){if((state!=SV_READY && state!=SV_RUNNING) || !isolated() || !(load(PBAM_ISO_D+0x100)&PBAM_ISO_BIT))return -1;}
  else if(v==2){if(state!=SV_READY && state!=SV_RUNNING && state!=SV_CLOSING)return -1;}
  else if(v==0){if(state!=SV_CLOSING || N.saved_ctl!=0 || !quiet())return -1;}
  else return -1;
  N.ctl++;__asm__ volatile("msr cntv_ctl_el0,%0\n isb"::"r"(v):"memory");
 }else return -1;
 return 0;
}
static int map(void *opaque,int on){
 if(opaque!=&N || !safe() || (on!=0 && on!=1))return -1;
 unsigned *attempt=on?&N.map_on:&N.map_off;
 if(*attempt || (on?N.service.state!=SV_STARTING:N.service.state!=SV_CLOSING))return -1;
 *attempt=1;return EFI_ERROR(PbamTimerMapping(&N.mapping,(BOOLEAN)on))?-1:0;
}
/* A failed nested IRQ must never return into CoreRestoreTpl and reopen I.
 * Retain the original hardware test guard; never pet/rearm it in this trap. */
static void stop(void *opaque){
 (void)opaque;__asm__ volatile("msr daifset,#2\n isb":::"memory");
 for(;;)__asm__ volatile("wfe":::"memory");
}
static VOID EFIAPI handler(EFI_EXCEPTION_TYPE kind,EFI_SYSTEM_CONTEXT context){
 EFI_STATUS rc=PbamTimerArchIrq(&N.arch,(unsigned)kind,context);
 if(EFI_ERROR(rc)){if(context.SystemContextAArch64)context.SystemContextAArch64->SPSR|=0x80;stop(&N);}
}
static int hook(void *opaque,int on){
 if(opaque!=&N || !safe() || !N.cpu || (on!=0 && on!=1))return -1;
 unsigned *attempt=on?&N.hook_on:&N.hook_off;
 if(*attempt || (on?N.service.state!=SV_STARTING:N.service.state!=SV_CLOSING))return -1;
 *attempt=1;
 return EFI_ERROR(N.cpu->RegisterInterruptHandler(N.cpu,EXCEPT_AARCH64_IRQ,on?handler:NULL))?-1:0;
}
EFI_STATUS PbamTimerNativePrepare(EFI_SYSTEM_TABLE *st,PbamTimerArch **out){
 if(!st || !st->BootServices || !out)return EFI_INVALID_PARAMETER;
 if(N.attempted)return EFI_ALREADY_STARTED;
 N.attempted=1;
 uint64_t daif=0;if(PbamTimerArchNativeMask(NULL,&daif) || daif!=0x3c0)return EFI_UNSUPPORTED;
 N.bs=st->BootServices;
 __asm__ volatile("mrs %0,vbar_el1":"=r"(N.vbar));
 N.saved_ctl=timer_ctl();__asm__ volatile("mrs %0,cntv_cval_el0":"=r"(N.saved_cval));
 if(!N.vbar || (N.vbar&0x7ff) || N.vbar>MAX_UINT32 || (N.saved_ctl!=0 && N.saved_ctl!=2))return EFI_UNSUPPORTED;
 VOID *existing=NULL;
 if(N.bs->LocateProtocol(&gHardwareInterruptProtocolGuid,NULL,&existing)!=EFI_NOT_FOUND ||
    N.bs->LocateProtocol(&gEfiTimerArchProtocolGuid,NULL,&existing)!=EFI_NOT_FOUND)return EFI_ALREADY_STARTED;
 EFI_STATUS rc=N.bs->LocateProtocol(&gEfiCpuArchProtocolGuid,NULL,(VOID **)&N.cpu);
 if(EFI_ERROR(rc) || !N.cpu)return EFI_NOT_FOUND;
 CONST VOID *fdt;UINTN bytes,top;
 if(!OwnedBounds(&fdt,&bytes,&top))return EFI_COMPROMISED_DATA;
 PBAM_GIC_MAPPING_RESULT mapping;
 rc=PbamMapGicObservationPages(fdt,bytes,SEC_ARENA_BASE,top,&mapping);
 if(EFI_ERROR(rc) || !mapping.mapping_verified || mapping.pages_created!=2)return EFI_DEVICE_ERROR;
 N.mapping.low=SEC_ARENA_BASE;N.mapping.high=top;N.ready=1;
 PbamTimerServiceOps ops={{&N,cpu,read32,write32,write8},read_sys,write_sys,map,hook};
 if(PbamTimerServiceOpen(&N.service,&ops))return EFI_DEVICE_ERROR;
 PbamTimerArchGate gate={&N,PbamTimerArchNativeMask,PbamTimerArchNativeRestore,stop};
 rc=PbamTimerArchAttach(&N.arch,&N.service,N.bs,&gate);
 if(EFI_ERROR(rc))return rc;
 if(!safe())return EFI_DEVICE_ERROR;
 *out=&N.arch;return EFI_SUCCESS;
}

static EFI_GUID mReadyGuid=PBAM_TIMER_CPU_READY_GUID;
static EFI_STATUS EFIAPI validate_ready(PbamTimerCpuReady *this,EFI_CPU_ARCH_PROTOCOL *target){
 if(this!=&N.ready_protocol || target!=N.cpu || N.install_stage!=3 || N.validate_attempted)return EFI_DEVICE_ERROR;
 N.validate_attempted=1;
 if(!safe() || N.arch.fault || N.arch.exit_seen || !N.arch.notify || N.service.error ||
    !N.service.running || !N.service.hooked || !N.mapping.writable_verified ||
    N.service.cadence.period_100ns!=10000 || N.cpu->EnableInterrupt!=N.shadow_enable ||
    PbamPriorityCheck(&N.service.isolation,1))return EFI_DEVICE_ERROR;
 return EFI_SUCCESS;
}
static VOID EFIAPI activated_ready(PbamTimerCpuReady *this,EFI_CPU_ARCH_PROTOCOL *target){
 if(this!=&N.ready_protocol || target!=N.cpu || N.install_stage!=3 ||
    !N.validate_attempted || N.activated || !safe() ||
    N.cpu->EnableInterrupt==N.shadow_enable || PbamPriorityCheck(&N.service.isolation,1))stop(&N);
 N.activated=1;
}
static EFI_STATUS EFIAPI inspect(PbamTimerCpuReady *this,PbamTimerObservation *v){
 if(this!=&N.ready_protocol || !v || !N.activated || N.install_stage!=4)return EFI_NOT_READY;
 uint64_t saved=0;
 if(PbamTimerArchNativeMask(&N,&saved) || !safe() || N.arch.fault || N.service.error ||
    PbamPriorityCheck(&N.service.isolation,N.service.running))stop(&N);
 v->irqs=N.service.irqs;v->notifications=N.arch.notifications;v->elapsed_100ns=N.arch.elapsed_100ns;
 v->period_100ns=N.service.running?N.service.cadence.period_100ns:0;
 v->last_iar=N.service.last_iar;v->last_elr=N.service.last_elr;v->last_spsr=N.service.last_spsr;
 v->ctl=timer_ctl();__asm__ volatile("mrs %0,cntv_cval_el0":"=r"(v->cval));v->count=count();
 v->enable=load(PBAM_ISO_D+0x100);v->pending=load(PBAM_ISO_D+0x200);v->active=load(PBAM_ISO_D+0x300);
 v->pmr=load(PBAM_ISO_C+4);v->priority=load(PBAM_ISO_D+0x414)&255;
 v->error=N.service.error;v->state=N.service.state;v->activated=N.activated;
 if(PbamTimerArchNativeRestore(&N,saved))stop(&N);
 return EFI_SUCCESS;
}
static VOID EFIAPI exit_event(EFI_EVENT event,VOID *context){
 if(context!=&N || !N.activated)stop(&N);
 PbamTimerArchExitEvent(event,&N.arch);
 if(N.arch.fault || !N.arch.exit_seen || N.service.running)stop(&N);
}
EFI_STATUS PbamTimerNativeInstall(EFI_SYSTEM_TABLE *st){
 if(!st || !st->BootServices)return EFI_INVALID_PARAMETER;
 VOID *existing=NULL;
 if(st->BootServices->LocateProtocol(&mReadyGuid,NULL,&existing)!=EFI_NOT_FOUND)return EFI_ALREADY_STARTED;
 PbamTimerArch *arch=NULL;
 EFI_STATUS rc=PbamTimerNativePrepare(st,&arch);
 if(EFI_ERROR(rc) || arch!=&N.arch)stop(&N);
 N.shadow_enable=N.cpu->EnableInterrupt;
 /* Enforce an ordinary DXE-driver install context, AFTER isolation exists.
  * RestoreTPL may update the old CPU shadow flag, never bypass the handshake. */
 EFI_TPL tpl=N.bs->RaiseTPL(TPL_HIGH_LEVEL);
 if(tpl!=TPL_APPLICATION)stop(&N);
 N.bs->RestoreTPL(tpl);
 uint64_t saved=0;
 if(PbamTimerArchNativeMask(&N,&saved) || saved!=0x3c0 || !safe())stop(&N);
 N.install_stage=1;N.event_attempted=1;
 rc=N.bs->CreateEvent(EVT_SIGNAL_EXIT_BOOT_SERVICES,TPL_NOTIFY,exit_event,&N,&N.exit_event);
 if(EFI_ERROR(rc) || !N.exit_event)stop(&N);
 if(EFI_ERROR(N.arch.protocol.SetTimerPeriod(&N.arch.protocol,10000)))stop(&N);
 N.timer_publish_attempted=1;
 rc=N.bs->InstallProtocolInterface(&N.timer_handle,&gEfiTimerArchProtocolGuid,EFI_NATIVE_INTERFACE,&N.arch.protocol);
 if(EFI_ERROR(rc) || !N.timer_handle || !N.arch.notify || !safe())stop(&N);
 N.install_stage=2;
 N.ready_protocol.revision=PBAM_TIMER_CPU_READY_REVISION;
 N.ready_protocol.Validate=validate_ready;N.ready_protocol.Activated=activated_ready;N.ready_protocol.Inspect=inspect;
 N.install_stage=3;N.ready_publish_attempted=1;
 rc=N.bs->InstallProtocolInterface(&N.ready_handle,&mReadyGuid,EFI_NATIVE_INTERFACE,&N.ready_protocol);
 /* This publication may have enabled real IRQ and delivered timer ticks.
  * Mask actual I before checking shared state; do NOT RestoreTPL here. */
 if(PbamTimerArchNativeMask(&N,&saved))stop(&N);
 if(EFI_ERROR(rc) || !N.ready_handle || !N.activated || (saved!=0x300 && saved!=0x340) ||
    N.cpu->EnableInterrupt==N.shadow_enable || N.arch.fault || N.service.error ||
    !safe() || PbamPriorityCheck(&N.service.isolation,1))stop(&N);
 N.install_stage=4;
 if(PbamTimerArchNativeRestore(&N,saved))stop(&N);
 return EFI_SUCCESS;
}
