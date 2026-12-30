/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Explicit DEBUG masked virtual-timer route diagnostic; NOT TimerArch/IRQ/XNU.
 * CPU DAIF stays 0x3c0. Only CNTV_CVAL_EL0 and CNTV_CTL_EL0 may be written.
 * GICD Device/RW/XN only while running, GICC always RO/XN; one PPI20 W1C.
 * No IAR/EOI/security/group/trigger/enable/guard/DAIF writes.
 * Unknown inherited SPI170/200/289 are preserved, NOT assigned ownership.
 */
#if !defined(PBAM_NATIVE_MASKED_TIMER_PENDING) || defined(MDEPKG_NDEBUG)
#error Masked timer route requires explicit DEBUG opt-in
#endif
#include <PiDxe.h>
#include <Guid/FdtHob.h>
#include <Library/HobLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include "../Sec/BoardLayout.h"
#include "../Sec/DebugJournalDescriptor.h"
#include "../Library/MemoryMapLib/GicObservationMapping.h"
#include "../Library/MemoryMapLib/MaskedTimerPending.h"
#include "../Library/MemoryMapLib/Ppi20PendingMapping.h"
#include "NativeMaskedTimerPendingJournal.h"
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
static VOID Cpu(PbamMaskedPendingContext *c) {
 __asm__ volatile("mrs %0,CurrentEL":"=r"(c->current_el));
 __asm__ volatile("mrs %0,daif":"=r"(c->daif));
 __asm__ volatile("mrs %0,cntv_ctl_el0":"=r"(c->cntv_ctl));
 __asm__ volatile("mrs %0,cntfrq_el0":"=r"(c->cntfrq));
 __asm__ volatile("mrs %0,mpidr_el1":"=r"(c->mpidr));
}
typedef struct {
 UINTN slot;unsigned nonce,reads,sysreads,writes,rows,write_step;
 UINT64 saved_ctl,saved_cval,saved_count;
 unsigned clear_attempted,assert_seen;BOOLEAN distributor_writable,final_buffered;
 unsigned final_values[5];
} NATIVE_ROUTE_IO;
static BOOLEAN CpuInvariant(VOID) {
 PbamMaskedPendingContext c={0};Cpu(&c);
 /* Deliberately NOT invariant CNTV_CTL: this profile owns its bounded
  * temporary timer state. Core and write-sequence gates validate it. */
 return c.current_el==4 && c.daif==0x3c0 && c.cntfrq==19200000 && !(c.mpidr&0xff00ffffffULL);
}
static int NativeRead(VOID *context,uint64_t address,uint32_t *value) {
 NATIVE_ROUTE_IO *io=context;
 UINT64 off=address-PBAM_GICD_BASE;
 if(!value || io->reads>=300100 || !CpuInvariant() ||
   !(off==4 || off==0x200 || off==0x300 || (off>=0x100 && off<=0x128 && !(off&3))))return -1;
 *value=*(CONST volatile UINT32 *)(UINTN)address;
 __asm__ volatile("dsb sy":::"memory");io->reads++;return 0;
}
static int NativeReadSys(VOID *context,unsigned key,uint64_t *value) {
 NATIVE_ROUTE_IO *io=context;
 if(!value || io->sysreads>=600200 || key>ROUTE_DAIF || !CpuInvariant())return -1;
 switch(key){
 case ROUTE_CNT:__asm__ volatile("mrs %0,cntvct_el0":"=r"(*value));break;
 case ROUTE_CTL:__asm__ volatile("mrs %0,cntv_ctl_el0":"=r"(*value));break;
 case ROUTE_CVAL:__asm__ volatile("mrs %0,cntv_cval_el0":"=r"(*value));break;
 case ROUTE_DAIF:__asm__ volatile("mrs %0,daif":"=r"(*value));break;
 default:return -1;
 }
 io->sysreads++;return 0;
}
static int NativeWriteSys(VOID *context,unsigned key,uint64_t value) {
 NATIVE_ROUTE_IO *io=context;
 if(io->writes>=5 || (key!=ROUTE_CTL && key!=ROUTE_CVAL))return -1;
 /* Independent exact one-pass write ordering; cleanup may follow either
  * arming write's failed callback, never grant a retry or arbitrary MSR. */
 if(!io->write_step){
  if(key!=ROUTE_CVAL || value<=io->saved_count || value-io->saved_count>PBAM_ROUTE_HZ/20)return -1;
  io->write_step=1;
 }else if(io->write_step==1 && key==ROUTE_CTL && value==1)io->write_step=2;
 else if(io->write_step<=2 && key==ROUTE_CTL && value==2)io->write_step=3;
 else if(io->write_step==3 && key==ROUTE_CVAL && value==io->saved_cval)io->write_step=4;
 else if(io->write_step==4 && key==ROUTE_CTL && value==io->saved_ctl)io->write_step=5;
 else return -1;
 io->writes++; /* attempt recorded BEFORE any possibly failing instruction */
 if(!CpuInvariant())return -1;
 if(key==ROUTE_CVAL)__asm__ volatile("msr cntv_cval_el0,%0\n isb"::"r"(value):"memory");
 else __asm__ volatile("msr cntv_ctl_el0,%0\n isb"::"r"(value):"memory");
 return 0;
}
static int NativeWritePending(VOID *context,uint64_t address,uint32_t value) {
 NATIVE_ROUTE_IO *io=context;
 if(io->clear_attempted || !io->distributor_writable || !io->assert_seen ||
    io->rows!=2 || io->write_step!=3 || io->writes!=3 ||
    address!=PBAM_GICD_BASE+0x280 || value!=PBAM_ROUTE_BIT)return -1;
 io->clear_attempted=1; /* consume before any possibly failing instruction */
 if(!CpuInvariant())return -1;
 UINT64 ctl;__asm__ volatile("mrs %0,cntv_ctl_el0":"=r"(ctl));
 if((ctl&~4ULL)!=2)return -1;
 UINT32 active=*(CONST volatile UINT32 *)(UINTN)(PBAM_GICD_BASE+0x300);
 UINT32 enable=*(CONST volatile UINT32 *)(UINTN)(PBAM_GICD_BASE+0x100);
 UINT32 pending=*(CONST volatile UINT32 *)(UINTN)(PBAM_GICD_BASE+0x200);
 __asm__ volatile("dsb sy":::"memory");
 if(((active|enable)&PBAM_ROUTE_BIT) || !(pending&PBAM_ROUTE_BIT))return -1;
 /* W1C direct store; never RMW or other pending bits. Bank0 is CPU-local. */
 *(volatile UINT32 *)(UINTN)(PBAM_GICD_BASE+0x280)=PBAM_ROUTE_BIT;
 __asm__ volatile("dsb sy\n isb":::"memory");return 0;
}
static int NativePublish(VOID *context,unsigned row,const uint32_t values[5]) {
 NATIVE_ROUTE_IO *io=context;
 if(!values || row!=io->rows || row>=3 || !CpuInvariant())return -1;
 if(row==0 && (io->writes || values[0]!=io->saved_ctl ||
    values[1]!=(UINT32)io->saved_cval || values[2]!=(UINT32)(io->saved_cval>>32) ||
    ((values[3]|values[4])&PBAM_ROUTE_BIT)))return -1;
 if(row==1)io->assert_seen=values[0]>=19200 && values[0]<=192000 &&
    (values[1]&PBAM_ROUTE_BIT) && values[2]==5 &&
    (values[3]&PBAM_ROUTE_BIT) && (values[4]&~4u)==2;
 if(row==2){
  CopyMem(io->final_values,values,sizeof(io->final_values));
  io->final_buffered=TRUE;return 0; /* flush only AFTER RO mapping restoration */
 }
 if(!native_maskedpending_emit((volatile unsigned *)io->slot,4096,values,PBAM_MASKEDPENDING_INITIAL+row,io->nonce))return -1;
 io->rows++;return 0;
}
static EFI_STATUS Failure(NATIVE_ROUTE_IO *io,unsigned phase,EFI_STATUS status,unsigned a,unsigned b) {
 unsigned data[5]={phase,(unsigned)status,(unsigned)(status>>32),a,b};
 /* Three completed rows already contain primary error/restore flags. Never
  * overwrite a row or enlarge the fixed47+3/4096-byte extent for a failure. */
 if(io->rows<3)(VOID)native_maskedpending_emit((volatile unsigned *)io->slot,4096,data,PBAM_MASKEDPENDING_FAIL,io->nonce);
 return status;
}
EFI_STATUS EFIAPI PbamNativeMaskedTimerPending(EFI_SYSTEM_TABLE *st) {
 (VOID)st;UINT64 el;__asm__ volatile("mrs %0,CurrentEL":"=r"(el));if(el!=4)return EFI_UNSUPPORTED;
 PbamMaskedPendingContext cpu={0};Cpu(&cpu);
 if(cpu.daif!=0x3c0 || (cpu.cntv_ctl!=0 && cpu.cntv_ctl!=2) || cpu.cntfrq!=19200000 ||
    (cpu.mpidr&0xff00ffffffULL))return EFI_UNSUPPORTED;
 volatile unsigned *log=(volatile unsigned *)(UINTN)BOARD_LOG;unsigned long long slot=0;
 if(!journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&slot) || !IdentityPage((UINTN)slot,0,TRUE) ||
    !native_maskedpending_ready((CONST volatile unsigned *)(UINTN)slot,4096,log[6]))return EFI_NOT_READY;
 NATIVE_ROUTE_IO io={0};io.slot=(UINTN)slot;io.nonce=log[6];io.saved_ctl=cpu.cntv_ctl;
 CONST VOID *dt;UINTN bytes,top;
 if(!OwnedBounds(&dt,&bytes,&top))return Failure(&io,1,EFI_COMPROMISED_DATA,0,0);
 PBAM_GIC_MAPPING_RESULT mapping;
 EFI_STATUS status=PbamMapGicObservationPages(dt,bytes,SEC_ARENA_BASE,top,&mapping);
 if(EFI_ERROR(status) || !mapping.mapping_verified || mapping.pages_created!=2)
  return Failure(&io,2,EFI_ERROR(status)?status:EFI_DEVICE_ERROR,(unsigned)mapping.pages_created,0);
 if(!CpuInvariant())return Failure(&io,3,EFI_UNSUPPORTED,0,0);
 __asm__ volatile("mrs %0,cntv_cval_el0":"=r"(io.saved_cval));
 __asm__ volatile("mrs %0,cntvct_el0":"=r"(io.saved_count));
 PBAM_PENDING_MAPPING permission={0};permission.low=SEC_ARENA_BASE;permission.high=top;
 status=PbamPendingMapping(&permission,TRUE);
 if(EFI_ERROR(status) || !permission.writable_verified){
  if(permission.promoted_attempted)(VOID)PbamPendingMapping(&permission,FALSE);
  return Failure(&io,2,EFI_ERROR(status)?status:EFI_DEVICE_ERROR,0,0);
 }
 io.distributor_writable=TRUE;
 cpu.runtime_binding_verified=1;cpu.distributor_rw_xn_identity_verified=1;
 cpu.cpu_interface_ro_xn_identity_verified=1;
 PbamMaskedPendingIo callbacks={&io,NativeRead,NativeReadSys,NativeWriteSys,NativePublish,NativeWritePending};PbamMaskedPending out;
 int result=PbamMaskedTimerPending(&cpu,&callbacks,&out);
 EFI_STATUS restore=PbamPendingMapping(&permission,FALSE);io.distributor_writable=FALSE;
 UINT64 ctl,cval;
 __asm__ volatile("mrs %0,cntv_ctl_el0":"=r"(ctl));
 __asm__ volatile("mrs %0,cntv_cval_el0":"=r"(cval));
 BOOLEAN restored=!EFI_ERROR(restore) && !permission.writable_verified;
 BOOLEAN valid=restored && !result && (out.flags&~PBAM_PENDING_CLEAR_ATTEMPTED)==PBAM_ROUTE_EXPECTED_FLAGS &&
  out.published==3 && io.rows==2 && io.final_buffered && io.writes==5 && io.write_step==5 &&
  (ctl&~4ULL)==io.saved_ctl && cval==io.saved_cval && CpuInvariant();
 if(io.rows==2 && io.final_buffered){
  if(restored)io.final_values[1]|=PBAM_PENDING_MAPPING_RESTORED;
  if(!valid && !io.final_values[0])io.final_values[0]=ROUTE_RESTORE;
  if(!native_maskedpending_emit((volatile unsigned *)io.slot,4096,io.final_values,PBAM_MASKEDPENDING_RESTORED,io.nonce))return EFI_DEVICE_ERROR;
  io.rows++;return valid?EFI_SUCCESS:EFI_DEVICE_ERROR;
 }
 return Failure(&io,4,EFI_DEVICE_ERROR,result?(unsigned)result:ROUTE_RESTORE,out.cleanup_error);
}
