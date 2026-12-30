/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Distinct DEBUG PPI20 diagnostic, not an installed IRQ/TimerArch provider.
 * No security-group/distributor-control/target/trigger/guard writes.
 * Independent CPU0 PMR and owned disabled PPI20 priority-byte isolation.
 * Original CpuArch exception registration/context/ERET are used unmodified.
 */
#if !defined(PBAM_NATIVE_ISOLATED_PPI20_IRQ) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG native PPI20 diagnostic only
#endif
#include <PiDxe.h>
#include <Guid/FdtHob.h>
#include <Library/HobLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include "../Sec/BoardLayout.h"
#include "../Sec/DebugJournalDescriptor.h"
#include "../Library/MemoryMapLib/GicObservationMapping.h"
#include "../Library/MemoryMapLib/GicStateSnapshot.h"
#include "NativeIsolatedPpi20Journal.h"
#include "../Library/MemoryMapLib/Ppi20IsolatedIrqMapping.h"
#include "../Library/MemoryMapLib/Ppi20IsolatedIrqLifecycle.h"
#include <Protocol/Cpu.h>
#include <Protocol/DebugSupport.h>
#include <Protocol/HardwareInterrupt.h>
#include <Protocol/Timer.h>
#include <Library/UefiBootServicesTableLib.h>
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


_Static_assert(OFFSET_OF(PbamIsolatedIrq,irq_count)==0,"assembly count offset");
_Static_assert(EXCEPT_AARCH64_IRQ==1,"original IRQ type");
extern VOID EFIAPI PbamIsolatedPpi20Wait(PbamIsolatedIrq *,UINT64);
extern VOID PbamIsolatedPpi20WindowStart(VOID);
extern VOID PbamIsolatedPpi20WindowEnd(VOID);
typedef struct {
 PbamIsolatedIrq run;PBAM_ISOLATED_PPI20_MAPPING mapping;
 EFI_CPU_ARCH_PROTOCOL *cpu;UINTN slot;unsigned nonce,rows;UINT64 vbar;
 UINT64 saved_ctl,saved_cval,saved_counter;
 unsigned pmr_set,pmr_restore,priority_set,priority_restore,enable,disable,eoi,iar;
 unsigned route_clear,irq_clear,cval_route,cval_arm,cval_restore,ctl_route,ctl_arm,ctl_restore,stop_route,stop_irq;
 unsigned hook_on,hook_off,wait,masked,map_on,map_off;
 UINT32 window_pmr,window_priority,final_pmr,final_priority;
 BOOLEAN ready,attempted;
} NATIVE_ISOLATED;
static NATIVE_ISOLATED N;
static const UINT32 inherited[11]={255,0,0,0,0,1024,256,0,0,2,0};
static const unsigned priority_offsets[6]={0x400,0x404,0x414,0x4a8,0x4c8,0x520};
static UINT32 Load32(UINTN a){UINT32 v=*(CONST volatile UINT32 *)a;__asm__ volatile("dsb sy":::"memory");return v;}
static UINT64 Ctl(VOID){UINT64 v;__asm__ volatile("mrs %0,cntv_ctl_el0":"=r"(v));return v;}
static BOOLEAN CpuSafe(VOID){
 UINT64 el,daif,hz,mpidr,vbar;
 __asm__ volatile("mrs %0,CurrentEL":"=r"(el));
 if(el!=4)return FALSE;
 __asm__ volatile("mrs %0,daif":"=r"(daif));__asm__ volatile("mrs %0,cntfrq_el0":"=r"(hz));
 __asm__ volatile("mrs %0,mpidr_el1":"=r"(mpidr));__asm__ volatile("mrs %0,vbar_el1":"=r"(vbar));
 return N.ready && daif==0x3c0 && hz==I20_HZ && !(mpidr&0xff00ffffffULL) && vbar==N.vbar;
}
static int NativeCpu(VOID *o,PbamIsoCpu *c){
 if(o!=&N || !c || !CpuSafe())return -1;
 __asm__ volatile("mrs %0,CurrentEL":"=r"(c->current_el));
 __asm__ volatile("mrs %0,daif":"=r"(c->daif));
 __asm__ volatile("mrs %0,cntfrq_el0":"=r"(c->hz));
 __asm__ volatile("mrs %0,mpidr_el1":"=r"(c->mpidr));
 c->ctl=Ctl();return 0;
}
static BOOLEAN OwnQuiet(VOID){
 UINT64 ctl=Ctl()&~4ULL;
 return (ctl==0 || ctl==2) && !((Load32(I20_D+0x100)|Load32(I20_D+0x200)|Load32(I20_D+0x300))&I20_BIT);
}
static BOOLEAN Priorities(UINT32 own){
 for(unsigned i=0;i<6;i++)if(Load32(I20_D+priority_offsets[i])!=(i==2?(0xa0a0a000|own):0xa0a0a0a0))return FALSE;
 return TRUE;
}
static int NativeRead32(VOID *o,uint64_t a,uint32_t *v){
 if(o!=&N || !v || !CpuSafe())return -1;
 BOOLEAN ok=a==I20_D || a==I20_D+4 || a==I20_D+8 || a==I20_D+0x200 ||
  (a>=I20_D+0x100 && a<=I20_D+0x128 && !(a&3)) ||
  (a>=I20_D+0x300 && a<=I20_D+0x328 && !(a&3)) ||
  a==I20_C || a==I20_C+4 || a==I20_C+8 || a==I20_C+0x14 || a==I20_C+0x18 || a==I20_C+0xfc;
 for(unsigned i=0;i<6;i++)if(a==I20_D+priority_offsets[i])ok=TRUE;
 if(a==I20_C+0xc){
  if(N.iar || !N.run.in_handler || N.run.phase!=I20_WAIT || !N.run.stage ||
     !N.mapping.writable_verified || !N.wait || !N.enable)return -1;
  N.iar=1;ok=TRUE;
 }
 if(!ok)return -1;
 *v=Load32((UINTN)a);return 0;
}
static int NativeWrite32(VOID *o,uint64_t a,uint32_t v){
 if(o!=&N || !CpuSafe() || !N.mapping.writable_verified || !N.run.rw_verified)return -1;
 unsigned phase=N.run.phase;unsigned *attempt=NULL;
 if(a==I20_C+4){
  if(v==0x90 && phase==I20_ISOLATE && !N.pmr_set && !N.pmr_restore && OwnQuiet() &&
     Load32(I20_C+4)==0xf0 && Priorities(0xa0))attempt=&N.pmr_set;
  if(v==0xf0 && (phase==I20_ISOLATE || phase==I20_CLEANUP) && N.pmr_set && !N.pmr_restore && OwnQuiet())attempt=&N.pmr_restore;
 }else if(v==I20_BIT){
  if(a==I20_D+0x100 && phase==I20_ARM && !N.enable && N.priority_set && N.pmr_set &&
     Load32(I20_C+4)==0x90 && Priorities(0x80) && OwnQuiet())attempt=&N.enable;
  if(a==I20_D+0x180 && (phase==I20_WAIT || phase==I20_CLEANUP) && N.enable && !N.disable)attempt=&N.disable;
  if(a==I20_D+0x280 && (phase==I20_MAP_CLEAR || phase==I20_CLEANUP) && (Ctl()&~4ULL)==2 &&
     !(Load32(I20_D+0x100)&I20_BIT)){
   if(!N.enable && !N.route_clear)attempt=&N.route_clear;
   if(N.enable && N.disable && !N.irq_clear)attempt=&N.irq_clear;
  }
 }else if(a==I20_C+0x10 && v==20 && (phase==I20_WAIT || phase==I20_CLEANUP) &&
   N.iar && !N.eoi && N.run.iar_accepted && N.run.iar==20 && N.disable &&
   (Ctl()&~4ULL)==2 && !(Load32(I20_D+0x100)&I20_BIT))attempt=&N.eoi;
 if(!attempt || *attempt)return -1;
 *attempt=1; /* independent one-shot ledger, before actual hardware store */
 *(volatile UINT32 *)(UINTN)a=v;__asm__ volatile("dsb sy\n isb":::"memory");return 0;
}
static int NativeWrite8(VOID *o,uint64_t a,uint8_t v){
 if(o!=&N || !CpuSafe() || !N.mapping.writable_verified || !N.run.rw_verified || a!=I20_D+0x414 || !OwnQuiet())return -1;
 unsigned phase=N.run.phase;unsigned *attempt=NULL;
 if(v==0x80 && phase==I20_ISOLATE && N.pmr_set && !N.priority_set && !N.priority_restore &&
    Load32(I20_C+4)==0x90 && Priorities(0xa0))attempt=&N.priority_set;
 if(v==0xa0 && (phase==I20_ISOLATE || phase==I20_CLEANUP) && N.priority_set && !N.priority_restore)attempt=&N.priority_restore;
 if(!attempt)return -1;
 *attempt=1;*(volatile UINT8 *)(UINTN)a=v;__asm__ volatile("dsb sy\n isb":::"memory");return 0;
}
static int NativeReadSys(VOID *o,unsigned n,uint64_t *v){
 if(o!=&N || !v || !CpuSafe())return -1;
 switch(n){
 case I20_CNT:__asm__ volatile("isb\n mrs %0,cntvct_el0":"=r"(*v)::"memory");break;
 case I20_CTL:*v=Ctl();break;
 case I20_CVAL:__asm__ volatile("mrs %0,cntv_cval_el0":"=r"(*v));break;
 case I20_DAIF:__asm__ volatile("mrs %0,daif":"=r"(*v));break;
 default:return -1;
 }return 0;
}
static int NativeWriteSys(VOID *o,unsigned n,uint64_t v){
 if(o!=&N || !CpuSafe())return -1;
 unsigned phase=N.run.phase;unsigned *attempt=NULL;
 if(n==I20_CVAL){
  if((phase==I20_ROUTE || phase==I20_ARM) && v==N.run.target && v>N.saved_counter && v<N.run.counter_limit)
   attempt=phase==I20_ROUTE?&N.cval_route:&N.cval_arm;
  if(phase==I20_CLEANUP && v==N.saved_cval)attempt=&N.cval_restore;
 }else if(n==I20_CTL){
  if(v==1 && phase==I20_ROUTE && N.cval_route)attempt=&N.ctl_route;
  if(v==1 && phase==I20_ARM && N.cval_arm && N.enable)attempt=&N.ctl_arm;
  if(v==2 && (phase==I20_MAP_CLEAR || phase==I20_WAIT || phase==I20_CLEANUP)){
   if(N.run.restore_ctl_attempted && phase==I20_CLEANUP && v==N.saved_ctl)attempt=&N.ctl_restore;
   else attempt=N.run.enable_attempted?&N.stop_irq:&N.stop_route;
  }
  if(phase==I20_CLEANUP && N.run.restore_ctl_attempted && v==N.saved_ctl && (v==0 || v==2))attempt=&N.ctl_restore;
 }
 if(!attempt || *attempt)return -1;
 *attempt=1;
 if(n==I20_CVAL)__asm__ volatile("msr cntv_cval_el0,%0\n isb"::"r"(v):"memory");
 else __asm__ volatile("msr cntv_ctl_el0,%0\n isb"::"r"(v):"memory");
 return 0;
}
static int NativeMap(VOID *o,int on){
 if(o!=&N || !CpuSafe() || (on!=0 && on!=1))return -1;
 unsigned *attempt=on?&N.map_on:&N.map_off;
 if(*attempt || (on?(N.run.phase!=I20_MAP_CLEAR || !(N.run.flags&(1u<<I20_F_ROUTE))):N.run.phase!=I20_CLEANUP))return -1;
 *attempt=1;return EFI_ERROR(PbamIsolatedPpi20Mapping(&N.mapping,(BOOLEAN)on))?-1:0;
}
static VOID EFIAPI NativeHandler(EFI_EXCEPTION_TYPE kind,EFI_SYSTEM_CONTEXT ctx){
 EFI_SYSTEM_CONTEXT_AARCH64 *c=ctx.SystemContextAArch64;
 if(!c)return;
 PbamIsolatedIrqOnIrq(&N.run,(unsigned)kind,c->ELR,c->SPSR,c->X19,c->X20);
 c->SPSR|=0x80; /* Original frame/ELR/ERET, no fault skipping. */
}
static int NativeHook(VOID *o,int on){
 if(o!=&N || !CpuSafe() || !N.cpu || (on!=0 && on!=1))return -1;
 unsigned *attempt=on?&N.hook_on:&N.hook_off;
 if(*attempt || (on?N.run.phase!=I20_HOOK:(N.run.phase!=I20_CLEANUP || !N.run.hooked)))return -1;
 *attempt=1;return EFI_ERROR(N.cpu->RegisterInterruptHandler(N.cpu,EXCEPT_AARCH64_IRQ,on?NativeHandler:NULL))?-1:0;
}
static int NativeMask(VOID *o){
 if(o!=&N || !N.ready || N.masked)return -1;
 N.masked=1;__asm__ volatile("msr daifset,#2\n isb":::"memory");return CpuSafe()?0:-1;
}
static int NativeWait(VOID *o,PbamIsolatedIrq *c,uint64_t deadline){
 if(o!=&N || c!=&N.run || !CpuSafe() || N.wait || c->phase!=I20_WAIT || c->stage!=1 || deadline!=c->deadline ||
    !N.mapping.writable_verified || !N.hook_on || !N.enable || N.disable || !Priorities(0x80))return -1;
 for(unsigned i=0;i<11;i++)if(Load32(I20_D+0x100+4*i)!=(inherited[i]|(!i?I20_BIT:0)) || Load32(I20_D+0x300+4*i))return -1;
 N.window_pmr=Load32(I20_C+4);N.window_priority=Load32(I20_D+0x414)&255;
 UINT32 hppir=Load32(I20_C+0x18);
 if(N.window_pmr!=0x90 || N.window_priority!=0x80 || (hppir!=1023 && hppir!=20))return -1;
 N.wait=1;PbamIsolatedPpi20Wait(c,deadline);return CpuSafe()?0:-1;
}
static int NativeCheckpoint(VOID *o,const PbamIsolatedIrq *c){
 if(o!=&N || c!=&N.run || !CpuSafe() || N.rows || c->flags!=1 || c->phase!=I20_PRE ||
    c->initial_ctl!=N.saved_ctl || c->initial_cval!=N.saved_cval)return -1;
 unsigned d[5]={(unsigned)c->initial_ctl|(Load32(I20_C+4)<<8)|((Load32(I20_D+0x414)&255)<<16),
  (unsigned)c->initial_cval,(unsigned)(c->initial_cval>>32),c->initial_enable,c->initial_pending};
 if(!native_isoi20_emit((volatile unsigned *)N.slot,4096,d,PBAM_ISOI20_PRE,N.nonce))return -1;
 N.rows++;return 0;
}
static EFI_STATUS Failure(unsigned phase,EFI_STATUS status,unsigned a,unsigned b){
 unsigned d[5]={phase,(unsigned)status,(unsigned)(status>>32),a,b};
 if(N.rows<3)(VOID)native_isoi20_emit((volatile unsigned *)N.slot,4096,d,PBAM_ISOI20_FAIL,N.nonce);
 return status;
}
EFI_STATUS EFIAPI PbamNativeIsolatedPpi20Irq(EFI_SYSTEM_TABLE *st){
 (VOID)st;UINT64 el,daif,hz,mpidr;
 __asm__ volatile("mrs %0,CurrentEL":"=r"(el));if(el!=4 || N.attempted)return EFI_UNSUPPORTED;
 N.attempted=TRUE;
 __asm__ volatile("mrs %0,daif":"=r"(daif));__asm__ volatile("mrs %0,cntfrq_el0":"=r"(hz));
 __asm__ volatile("mrs %0,mpidr_el1":"=r"(mpidr));__asm__ volatile("mrs %0,vbar_el1":"=r"(N.vbar));
 N.saved_ctl=Ctl();__asm__ volatile("mrs %0,cntv_cval_el0":"=r"(N.saved_cval));
 __asm__ volatile("mrs %0,cntvct_el0":"=r"(N.saved_counter));
 if(daif!=0x3c0 || (N.saved_ctl!=0 && N.saved_ctl!=2) || hz!=I20_HZ || (mpidr&0xff00ffffffULL) ||
    !N.vbar || (N.vbar&0x7ff) || N.vbar>MAX_UINT32)return EFI_UNSUPPORTED;
 volatile unsigned *log=(volatile unsigned *)(UINTN)BOARD_LOG;unsigned long long slot=0;
 if(!journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&slot) || !IdentityPage((UINTN)slot,0,TRUE) ||
    !native_isoi20_ready((CONST volatile unsigned *)(UINTN)slot,4096,log[6]))return EFI_NOT_READY;
 N.slot=(UINTN)slot;N.nonce=log[6];
 CONST VOID *dt;UINTN bytes,top;
 if(!OwnedBounds(&dt,&bytes,&top))return Failure(1,EFI_COMPROMISED_DATA,0,0);
 PBAM_GIC_MAPPING_RESULT mapping;
 EFI_STATUS status=PbamMapGicObservationPages(dt,bytes,SEC_ARENA_BASE,top,&mapping);
 if(EFI_ERROR(status) || !mapping.mapping_verified || mapping.pages_created!=2)
  return Failure(2,EFI_ERROR(status)?status:EFI_DEVICE_ERROR,(unsigned)mapping.pages_created,0);
 N.mapping.low=SEC_ARENA_BASE;N.mapping.high=top;
 VOID *existing=NULL;
 if(gBS->LocateProtocol(&gHardwareInterruptProtocolGuid,NULL,&existing)!=EFI_NOT_FOUND ||
    gBS->LocateProtocol(&gEfiTimerArchProtocolGuid,NULL,&existing)!=EFI_NOT_FOUND)return Failure(3,EFI_ALREADY_STARTED,0,0);
 status=gBS->LocateProtocol(&gEfiCpuArchProtocolGuid,NULL,(VOID **)&N.cpu);
 if(EFI_ERROR(status) || !N.cpu)return Failure(3,EFI_NOT_FOUND,0,0);
 N.ready=TRUE;
 PbamIsolatedIrqOps o={&N,NativeCpu,NativeRead32,NativeWrite32,NativeWrite8,NativeReadSys,NativeWriteSys,NativeMap,NativeHook,NativeMask,NativeWait,NativeCheckpoint};
 int rc=PbamIsolatedIrqRun(&N.run,&o,(UINTN)PbamIsolatedPpi20WindowStart,(UINTN)PbamIsolatedPpi20WindowEnd);
 if(!N.rows)return Failure(3,EFI_DEVICE_ERROR,N.run.failed_key,N.run.failed_value);
 if(!CpuSafe())return Failure(4,EFI_DEVICE_ERROR,N.run.error,N.run.flags);
 N.final_pmr=Load32(I20_C+4);N.final_priority=Load32(I20_D+0x414)&255;
 unsigned overflow=N.run.elr>MAX_UINT32 || N.run.spsr>MAX_UINT32 || N.run.route_ticks>MAX_UINT32 ||
  N.run.irq_ticks>MAX_UINT32 || N.run.irq_count>15 || N.run.final_ctl>7 || N.run.error>15 || N.run.cleanup_error>15 ||
  N.run.isolation.error>15 || N.run.isolation.cleanup_error>15 || N.run.failed_phase>15;
 unsigned d[5]={N.run.iar,(unsigned)N.run.elr,(unsigned)N.run.spsr,(unsigned)N.run.route_ticks,(unsigned)N.run.irq_ticks};
 if(!native_isoi20_emit((volatile unsigned *)N.slot,4096,d,PBAM_ISOI20_IRQ,N.nonce))return EFI_DEVICE_ERROR;
 N.rows++;
 d[0]=N.run.error|(N.run.failed_phase<<4)|(N.run.cleanup_error<<8)|(N.run.isolation.error<<12)|
  (N.run.isolation.cleanup_error<<16)|(N.run.irq_count<<20)|((unsigned)N.run.final_ctl<<24)|(overflow?0x80000000u:0);
 d[1]=N.run.flags;d[2]=N.run.final_enable;d[3]=N.run.final_pending;
 d[4]=N.window_pmr|(N.window_priority<<8)|(N.final_pmr<<16)|(N.final_priority<<24);
 if(!native_isoi20_emit((volatile unsigned *)N.slot,4096,d,PBAM_ISOI20_POST,N.nonce))return EFI_DEVICE_ERROR;
 N.rows++;
 return !rc && !overflow && N.run.flags==I20_SUCCESS_FLAGS && N.window_pmr==0x90 && N.window_priority==0x80 &&
  N.final_pmr==0xf0 && N.final_priority==0xa0?EFI_SUCCESS:EFI_DEVICE_ERROR;
}
