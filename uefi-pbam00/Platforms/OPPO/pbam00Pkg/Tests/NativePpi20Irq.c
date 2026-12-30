/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Distinct DEBUG PPI20 diagnostic, not an installed IRQ/TimerArch provider.
 * No security-group/distributor/interface/priority/target/trigger/guard writes.
 * Original CpuArch exception registration/context/ERET are used unmodified.
 */
#if !defined(PBAM_NATIVE_PPI20_IRQ) || defined(MDEPKG_NDEBUG)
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
#include "NativePpi20Journal.h"
#include "../Library/MemoryMapLib/Ppi20IrqMapping.h"
#include "../Library/MemoryMapLib/Ppi20IrqLifecycle.h"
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

_Static_assert(OFFSET_OF(PbamPpi20Context,irq_count)==0,"assembly count offset");
_Static_assert(EXCEPT_AARCH64_IRQ==1,"exact original exception type");
extern VOID EFIAPI PbamPpi20Wait(PbamPpi20Context *,UINT64);
extern VOID PbamPpi20WindowStart(VOID);
extern VOID PbamPpi20WindowEnd(VOID);
typedef struct {
 PbamPpi20Context run;PBAM_PPI20_MAPPING mapping;
 EFI_CPU_ARCH_PROTOCOL *cpu;UINTN slot;unsigned nonce,rows;UINT64 vbar;
 BOOLEAN ready,attempted;
} NATIVE_PPI20;
static NATIVE_PPI20 N;
static BOOLEAN CpuSafe(VOID){
 UINT64 el,daif,hz,mpidr;
 __asm__ volatile("mrs %0,CurrentEL":"=r"(el));
 __asm__ volatile("mrs %0,daif":"=r"(daif));
 __asm__ volatile("mrs %0,cntfrq_el0":"=r"(hz));
 __asm__ volatile("mrs %0,mpidr_el1":"=r"(mpidr));
 return N.ready && el==4 && daif==0x3c0 && hz==PPI20_HZ && !(mpidr&0xff00ffffffULL);
}
static int NativeRead32(VOID *opaque,uint64_t address,uint32_t *value){
 if(opaque!=&N || !value || !CpuSafe())return -1;
 BOOLEAN allowed=(address==PPI20_D || address==PPI20_D+4 || address==PPI20_D+8 ||
  address==PPI20_D+0x414 || address==PPI20_D+0x200 ||
  (address>=PPI20_D+0x100 && address<=PPI20_D+0x128 && !(address&3)) ||
  (address>=PPI20_D+0x300 && address<=PPI20_D+0x328 && !(address&3)) ||
  address==PPI20_C+0xfc || address==PPI20_C || address==PPI20_C+4 || address==PPI20_C+8 ||
  address==PPI20_C+0x14 || address==PPI20_C+0x18);
 if(address==PPI20_C+0xc)allowed=N.run.in_handler && N.run.stage==1 &&
   N.run.iar_reads==1 && N.run.rw_verified && N.mapping.writable_verified;
 if(!allowed)return -1;
 *value=*(CONST volatile UINT32 *)(UINTN)address;
 __asm__ volatile("dsb sy":::"memory");return 0;
}
static int NativeWrite32(VOID *opaque,uint64_t address,uint32_t value){
 if(opaque!=&N || !CpuSafe() || !N.run.rw_verified || !N.mapping.writable_verified)return -1;
 BOOLEAN allowed=FALSE;
 if(address==PPI20_D+0x100 && value==PPI20_BIT)allowed=N.run.phase==4 && N.run.enable_maybe;
 if(address==PPI20_D+0x180 && value==PPI20_BIT)allowed=N.run.enable_maybe && (N.run.phase==5 || N.run.phase==6);
 if(address==PPI20_D+0x280 && value==PPI20_BIT)allowed=N.run.own_pending && (N.run.phase==3 || N.run.phase==6);
 if(address==PPI20_C+0x10 && value==20)allowed=N.run.iar==20 && N.run.iar_reads==1 &&
   N.run.eoi_writes==1 && !N.run.enable_maybe && (N.run.in_handler || N.run.phase==6);
 if(!allowed)return -1;
 *(volatile UINT32 *)(UINTN)address=value;
 __asm__ volatile("dsb sy\n isb":::"memory");return 0;
}
static int NativeReadSys(VOID *opaque,unsigned n,uint64_t *value){
 if(opaque!=&N || !value || !CpuSafe())return -1;
 UINT64 v;
 switch(n){
 case PPI20_CNT:__asm__ volatile("isb\n mrs %0,cntvct_el0":"=r"(v)::"memory");break;
 case PPI20_CTL:__asm__ volatile("mrs %0,cntv_ctl_el0":"=r"(v));break;
 case PPI20_CVAL:__asm__ volatile("mrs %0,cntv_cval_el0":"=r"(v));break;
 case PPI20_DAIF:__asm__ volatile("mrs %0,daif":"=r"(v));break;
 default:return -1;
 }
 *value=v;return 0;
}
static int NativeWriteSys(VOID *opaque,unsigned n,uint64_t value){
 if(opaque!=&N || !CpuSafe() || !N.run.timer_touched)return -1;
 unsigned phase=N.run.phase;
 if(n==PPI20_CVAL){
  if(!(((phase==2 || phase==4) && value==N.run.target) || (phase==6 && value==N.run.initial_cval)))return -1;
  __asm__ volatile("msr cntv_cval_el0,%0\n isb"::"r"(value):"memory");
 }else if(n==PPI20_CTL){
  if(!((value==1 && (phase==2 || phase==4)) ||
       (value==2 && (phase==3 || phase==5 || phase==6)) ||
       (phase==6 && value==N.run.initial_ctl && (value==0 || value==2))))return -1;
  __asm__ volatile("msr cntv_ctl_el0,%0\n isb"::"r"(value):"memory");
 }else return -1;
 return 0;
}
static int NativeMap(VOID *opaque,int write){
 if(opaque!=&N || !CpuSafe() || (write!=0 && write!=1))return -1;
 if(write && (!(N.run.flags&(1u<<PPI20_F_ROUTE)) || N.run.phase!=3))return -1;
 if(!write && N.run.phase!=6)return -1;
 return EFI_ERROR(PbamPpi20Mapping(&N.mapping,(BOOLEAN)write))?-1:0;
}
static VOID EFIAPI NativePpi20Handler(EFI_EXCEPTION_TYPE kind,EFI_SYSTEM_CONTEXT ctx){
 EFI_SYSTEM_CONTEXT_AARCH64 *c=ctx.SystemContextAArch64;
 if(!c)return;
 PbamPpi20OnIrq(&N.run,(unsigned)kind,c->ELR,c->SPSR,c->X19,c->X20);
 /* Restore the caller's masked-I environment through ORIGINAL exception ERET.
  * Never skip/advance an ELR or resume a synchronous firmware/kernel fault. */
 c->SPSR|=0x80;
}
static int NativeHook(VOID *opaque,int install){
 if(opaque!=&N || !CpuSafe() || !N.cpu || (install!=0 && install!=1))return -1;
 if(install && N.run.phase!=2)return -1;
 if(!install && (N.run.phase!=6 || !N.run.hooked))return -1;
 return EFI_ERROR(N.cpu->RegisterInterruptHandler(N.cpu,EXCEPT_AARCH64_IRQ,install?NativePpi20Handler:NULL))?-1:0;
}
static int NativeMask(VOID *opaque){
 if(opaque!=&N || !N.ready)return -1;
 __asm__ volatile("msr daifset,#2\n isb":::"memory");return CpuSafe()?0:-1;
}
static int NativeWait(VOID *opaque,PbamPpi20Context *c,uint64_t deadline){
 if(opaque!=&N || c!=&N.run || !CpuSafe() || c->phase!=5 || c->stage!=1 || deadline!=c->expected_deadline)return -1;
 PbamPpi20Wait(c,deadline);return CpuSafe()?0:-1;
}
static int NativeCheckpoint(VOID *opaque,const PbamPpi20Context *c){
 if(opaque!=&N || c!=&N.run || !CpuSafe() || N.rows || c->flags!=1 || c->phase!=1)return -1;
 unsigned data[5]={(unsigned)N.vbar,(unsigned)PPI20_HZ,(unsigned)c->initial_ctl,c->initial_enable,c->initial_pending};
 if(!native_ppi_emit((volatile unsigned *)N.slot,4096,data,PBAM_PPI_PRE,N.nonce))return -1;
 N.rows++;return 0;
}
static EFI_STATUS NativeFailure(unsigned phase,EFI_STATUS status,unsigned a,unsigned b){
 unsigned data[5]={phase,(unsigned)status,(unsigned)(status>>32),a,b};
 (VOID)native_ppi_emit((volatile unsigned *)N.slot,4096,data,PBAM_PPI_FAIL,N.nonce);
 return status;
}
EFI_STATUS EFIAPI PbamNativePpi20Irq(EFI_SYSTEM_TABLE *st){
 (VOID)st;UINT64 el,daif,ctl,hz,mpidr;
 __asm__ volatile("mrs %0,CurrentEL":"=r"(el));if(el!=4 || N.attempted)return EFI_UNSUPPORTED;
 N.attempted=TRUE;
 __asm__ volatile("mrs %0,daif":"=r"(daif));__asm__ volatile("mrs %0,cntv_ctl_el0":"=r"(ctl));
 __asm__ volatile("mrs %0,cntfrq_el0":"=r"(hz));__asm__ volatile("mrs %0,mpidr_el1":"=r"(mpidr));
 __asm__ volatile("mrs %0,vbar_el1":"=r"(N.vbar));
 if(daif!=0x3c0 || (ctl!=0 && ctl!=2) || hz!=PPI20_HZ || (mpidr&0xff00ffffffULL) ||
    !N.vbar || (N.vbar&0x7ff) || N.vbar>MAX_UINT32)return EFI_UNSUPPORTED;
 volatile unsigned *log=(volatile unsigned *)(UINTN)BOARD_LOG;unsigned long long slot=0;
 if(!journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&slot) || !IdentityPage((UINTN)slot,0,TRUE) ||
    !native_ppi_ready((CONST volatile unsigned *)(UINTN)slot,4096,log[6]))return EFI_NOT_READY;
 N.slot=(UINTN)slot;N.nonce=log[6];
 CONST VOID *dt;UINTN bytes,top;
 if(!OwnedBounds(&dt,&bytes,&top))return NativeFailure(1,EFI_COMPROMISED_DATA,0,0);
 PBAM_GIC_MAPPING_RESULT mapping;
 EFI_STATUS status=PbamMapGicObservationPages(dt,bytes,SEC_ARENA_BASE,top,&mapping);
 if(EFI_ERROR(status) || !mapping.mapping_verified || mapping.pages_created!=2)
  return NativeFailure(2,EFI_ERROR(status)?status:EFI_DEVICE_ERROR,(unsigned)mapping.pages_created,0);
 N.mapping.low=SEC_ARENA_BASE;N.mapping.high=top;
 VOID *existing=NULL;
 /* Do not coexist with an installed interrupt controller/timer provider. */
 if(gBS->LocateProtocol(&gHardwareInterruptProtocolGuid,NULL,&existing)!=EFI_NOT_FOUND ||
    gBS->LocateProtocol(&gEfiTimerArchProtocolGuid,NULL,&existing)!=EFI_NOT_FOUND)
  return NativeFailure(3,EFI_ALREADY_STARTED,0,0);
 status=gBS->LocateProtocol(&gEfiCpuArchProtocolGuid,NULL,(VOID **)&N.cpu);
 if(EFI_ERROR(status) || !N.cpu)return NativeFailure(3,EFI_NOT_FOUND,0,0);
 N.ready=TRUE;
 PbamPpi20Ops ops={&N,NativeRead32,NativeWrite32,NativeReadSys,NativeWriteSys,NativeMap,NativeHook,NativeMask,NativeWait,NativeCheckpoint};
 int result=PbamPpi20Run(&N.run,&ops,(UINTN)PbamPpi20WindowStart,(UINTN)PbamPpi20WindowEnd);
 if(!N.rows){
  if(N.run.phase==1 && N.run.error==PPI20_PREFLIGHT && N.run.preflight_key)
   return NativeFailure(3,EFI_DEVICE_ERROR,N.run.preflight_key,N.run.preflight_observed);
  return NativeFailure(3,EFI_DEVICE_ERROR,N.run.error,N.run.flags);
 }
 unsigned overflow=(N.run.elr>MAX_UINT32 || N.run.route_ticks>MAX_UINT32 || N.run.irq_ticks>MAX_UINT32 || N.run.irq_count>255 || N.run.final_ctl>7);
 unsigned data[5]={N.run.iar,(unsigned)N.run.elr,(unsigned)N.run.spsr,
   N.run.route_ticks>MAX_UINT32?MAX_UINT32:(unsigned)N.run.route_ticks,
   N.run.irq_ticks>MAX_UINT32?MAX_UINT32:(unsigned)N.run.irq_ticks};
 if(!native_ppi_emit((volatile unsigned *)N.slot,4096,data,PBAM_PPI_IRQ,N.nonce))return EFI_DEVICE_ERROR;
 data[0]=N.run.error|(N.run.failed_phase<<16);data[1]=N.run.flags|(overflow?0x80000000u:0);
 data[2]=N.run.final_enable;data[3]=N.run.final_pending;data[4]=(unsigned)N.run.final_ctl|(N.run.irq_count<<8);
 if(!native_ppi_emit((volatile unsigned *)N.slot,4096,data,PBAM_PPI_POST,N.nonce))return EFI_DEVICE_ERROR;
 return !result && !overflow && N.run.flags==PPI20_EXPECTED_FLAGS?EFI_SUCCESS:EFI_DEVICE_ERROR;
}
