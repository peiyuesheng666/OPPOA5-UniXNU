/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Distinct masked-pending diagnostic permissions: GICD only, GICC stays RO. No hardware-register access here.
 */
#if !defined(PBAM_NATIVE_MASKED_TIMER_PENDING) || defined(MDEPKG_NDEBUG)
#error Explicit native PPI20 DEBUG diagnostic only
#endif
#include "Ppi20PendingMapping.h"
#include "GicStateSnapshot.h"
#include "../../Sec/BoardLayout.h"
#include <Library/ArmMmuLib.h>
#include <Library/BaseMemoryLib.h>
#define PA_MASK 0x0000fffffffff000ULL
#define LEAF_RO_DEVICE_XN ((1ULL<<54)|(1ULL<<53)|(1ULL<<10)|(1ULL<<7)|3ULL)
static UINT64 Probe(UINTN va,BOOLEAN write) {
 UINT64 par;
 if(write)__asm__ volatile("at s1e1w,%0"::"r"(va):"memory");
 else __asm__ volatile("at s1e1r,%0"::"r"(va):"memory");
 __asm__ volatile("isb\n mrs %0,par_el1":"=r"(par)::"memory");return par;
}
static BOOLEAN Missing(UINTN page) {return (Probe(page,FALSE)&1) && (Probe(page,TRUE)&1);}
static BOOLEAN CpuReady(UINT64 *timer) {
 UINT64 el,daif,ctl,hz,mpidr,sctlr;
 __asm__ volatile("mrs %0,CurrentEL":"=r"(el));
 if(el!=4)return FALSE;
 __asm__ volatile("mrs %0,daif":"=r"(daif));
 __asm__ volatile("mrs %0,cntv_ctl_el0":"=r"(ctl));
 __asm__ volatile("mrs %0,cntfrq_el0":"=r"(hz));
 __asm__ volatile("mrs %0,mpidr_el1":"=r"(mpidr));
 __asm__ volatile("mrs %0,sctlr_el1":"=r"(sctlr));
 if(timer)*timer=ctl;
 return daif==0x3c0 && ((ctl&~4ULL)==0 || (ctl&~4ULL)==2) && hz==19200000 &&
  !(mpidr&0xff00ffffffULL) && (sctlr&1);
}
/* Tables are read only after bounds AND AT prove a normal WB identity page.
 * These checks establish access attributes, NOT the allocator/lifetime/owner;
 * caller still has to prove those using actual owned-RAM handoff evidence. */
static BOOLEAN TableReadable(UINTN page,UINTN low,UINTN high) {
 if((page&0xfff) || page<low || page>=high || high-page<4096)return FALSE;
 UINT64 p=Probe(page,FALSE);
 return !(p&1) && (p&PA_MASK)==page && (p>>56)==0xff;
}
static BOOLEAN RegimeRoot(UINTN low,UINTN high,UINTN *root,unsigned *first,UINT64 *attrs) {
 UINT64 tcr,ttbr,mair;
 __asm__ volatile("mrs %0,tcr_el1":"=r"(tcr));
 __asm__ volatile("mrs %0,ttbr0_el1":"=r"(ttbr));
 __asm__ volatile("mrs %0,mair_el1":"=r"(mair));
 unsigned t0=(unsigned)(tcr&63);
 /* Conservative 4KiB, <=48-bit PA, no tagged-address/hardware AF/DBM/HPD0 or
  * LPA2 interpretation. The original Mu regime uses TTBR0/ASID0, TTBR1 off.
  * Unsupported descriptors/regimes refuse; never alter them to make green. */
 if(t0<16 || t0>32 || (tcr&(3ULL<<14)) || (tcr&(1ULL<<7)) ||
    !(tcr&(1ULL<<23)) || ((tcr>>32)&7)>5 ||
    (tcr&((1ULL<<37)|(1ULL<<39)|(1ULL<<40)|(1ULL<<41)|(1ULL<<59))) ||
    (ttbr&~PA_MASK))return FALSE;
 *root=(UINTN)(ttbr&PA_MASK);*first=(t0-16)/9;*attrs=mair;
 return !(mair&255) && TableReadable(*root,low,high);
}
static BOOLEAN InspectLeaf(UINTN va,UINTN low,UINTN high,BOOLEAN readonly) {
 UINTN table;unsigned first;UINT64 mair;
 if(!RegimeRoot(low,high,&table,&first,&mair))return FALSE;
 for(unsigned level=first;level<=3;level++){
  if(!TableReadable(table,low,high))return FALSE;
  unsigned index=(unsigned)((va>>(39-9*level))&511);
  UINT64 v=((CONST volatile UINT64 *)table)[index];
  if(level<3){
   /* Require an ordinary table descriptor without hidden table permissions.
    * Block mappings would expose more than the exact requested page. */
   if((v&~PA_MASK)!=3)return FALSE;
   table=(UINTN)(v&PA_MASK);
  }else{
   if(v!=((UINT64)va|(LEAF_RO_DEVICE_XN & ~(readonly?0ULL:(1ULL<<7)))))return FALSE;
   unsigned attr=(unsigned)((v>>2)&7);
   if(((mair>>(8*attr))&255)!=0)return FALSE; /* Device-nGnRnE */
  }
 }
 UINT64 r=Probe(va,FALSE),w=Probe(va,TRUE);
 return !(r&1) && (r&PA_MASK)==va && !(r>>56) && (readonly?(w&1):(!(w&1) && (w&PA_MASK)==va && !(w>>56)));
}

EFI_STATUS PbamPendingMapping(PBAM_PENDING_MAPPING *m,BOOLEAN write){
 if(!m || (m->low&4095) || (m->high&4095) || m->low<SEC_ARENA_BASE ||
    m->high>SEC_TOP || m->low>=m->high)return EFI_INVALID_PARAMETER;
 UINT64 ctl,mair;UINTN root;unsigned level;
 if(!CpuReady(&ctl) || !RegimeRoot(m->low,m->high,&root,&level,&mair))return EFI_UNSUPPORTED;
 CONST UINTN pages[2]={PBAM_GICD_BASE,PBAM_GICC_BASE};
 CONST UINTN guards[3]={PBAM_GICD_BASE-4096,PBAM_GICD_BASE+4096,PBAM_GICC_BASE+4096};
 if(write){
  if(m->promoted_attempted || m->restore_attempted)return EFI_ALREADY_STARTED;
  for(unsigned i=0;i<2;i++)if(!InspectLeaf(pages[i],m->low,m->high,TRUE))return EFI_ACCESS_DENIED;
  m->root=root;m->level=level;m->mair=mair;
 }else{
  if(!m->promoted_attempted || m->restore_attempted)return EFI_ALREADY_STARTED;
  if(root!=m->root || level!=m->level || mair!=m->mair)return EFI_ACCESS_DENIED;
  if(!InspectLeaf(pages[0],m->low,m->high,TRUE) && !InspectLeaf(pages[0],m->low,m->high,FALSE))return EFI_ACCESS_DENIED;
  if(!InspectLeaf(pages[1],m->low,m->high,TRUE))return EFI_ACCESS_DENIED;
 }
 for(unsigned i=0;i<3;i++)if(!Missing(guards[i]))return EFI_ACCESS_DENIED;
 if(write)m->promoted_attempted=TRUE;else m->restore_attempted=TRUE;
 for(unsigned i=0;i<1;i++){
  EFI_STATUS status=ArmSetMemoryAttributes(pages[i],4096,
    EFI_MEMORY_UC|EFI_MEMORY_XP|(write?0:EFI_MEMORY_RO),0);
  if(EFI_ERROR(status))return status;
  if(!CpuReady(&ctl))return EFI_UNSUPPORTED;
 }
 if(!InspectLeaf(pages[0],m->low,m->high,!write) || !InspectLeaf(pages[1],m->low,m->high,TRUE))return EFI_DEVICE_ERROR;
 for(unsigned i=0;i<3;i++)if(!Missing(guards[i]))return EFI_DEVICE_ERROR;
 if(!RegimeRoot(m->low,m->high,&root,&level,&mair) || root!=m->root ||
    level!=m->level || mair!=m->mair || !CpuReady(&ctl))return EFI_ACCESS_DENIED;
 m->writable_verified=write;return EFI_SUCCESS;
}
