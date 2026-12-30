/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Explicit DEBUG USB wrapper observation mapping. SEC-only creator; no MMIO here.
 * QSCRATCH GENERAL_CFG=0x070f8808 lies in the wrapper, not its DWC3 child.
 * No BAM mapping, power/clock access guarantee or DMA/RAM ownership grant.
 * All mapping writes use the original Mu ArmSetMemoryAttributes API. No MMIO
 * access here. Translation probes and a bounded independent PTE inspection
 * must agree before a future caller may attempt the two bounded GENERAL_CFG reads.
 */
#if !defined(PBAM_NATIVE_USB_WRAPPER_SNAPSHOT) || defined(MDEPKG_NDEBUG)
#error Explicit USB wrapper DEBUG diagnostic only
#endif
#include "UsbWrapperObservationMapping.h"
#include "ReadOnlyUsbWrapperMu.h"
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
 return daif==0x3c0 && (ctl==0 || ctl==2) && hz==19200000 &&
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
static BOOLEAN InspectLeaf(UINTN va,UINTN low,UINTN high) {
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
   if(v!=((UINT64)va|LEAF_RO_DEVICE_XN))return FALSE;
   unsigned attr=(unsigned)((v>>2)&7);
   if(((mair>>(8*attr))&255)!=0)return FALSE; /* Device-nGnRnE */
  }
 }
 UINT64 r=Probe(va,FALSE),w=Probe(va,TRUE);
 return !(r&1) && (r&PA_MASK)==va && !(r>>56) && (w&1);
}
BOOLEAN PbamInspectUsbWrapperObservationPage(UINTN low,UINTN high) {
 if((low&4095) || (high&4095) || low<SEC_ARENA_BASE || high>SEC_TOP || low>=high)return FALSE;
 return Missing(0x070f7000) && InspectLeaf(0x070f8000,low,high) && Missing(0x070f9000);
}
EFI_STATUS PbamMapUsbWrapperObservationPage(CONST VOID *dt,UINTN available,
 UINTN low,UINTN high,PBAM_USB_WRAPPER_MAPPING_RESULT *out) {
 (VOID)PbamDwc3Snapshot; (VOID)PbamUsbWrapperObserve; /* no native reader/caller */
 if(!out)return EFI_INVALID_PARAMETER;
 ZeroMem(out,sizeof(*out));
 UINT64 initial_timer,mair;UINTN root;unsigned level;
 if(!CpuReady(&initial_timer))return EFI_UNSUPPORTED;
 if(available<40 || available>SIZE_2MB || (low&4095) || (high&4095) ||
    low<SEC_ARENA_BASE || high>SEC_TOP || low>=high)return EFI_INVALID_PARAMETER;
 if(!RegimeRoot(low,high,&root,&level,&mair))return EFI_UNSUPPORTED;
 if(!PbamDwc3Select(dt,(unsigned)available))return EFI_UNSUPPORTED;
 if(!Missing(0x070f7000) || !Missing(0x070f8000) || !Missing(0x070f9000))return EFI_ACCESS_DENIED;
 EFI_STATUS status=ArmSetMemoryAttributes(0x070f8000,4096,EFI_MEMORY_UC|EFI_MEMORY_RO|EFI_MEMORY_XP,0);
 if(EFI_ERROR(status))return status;
 out->pages_created=1;
 UINT64 final_timer,final_mair;UINTN final_root;unsigned final_level;
 if(!CpuReady(&final_timer) || final_timer!=initial_timer ||
    !RegimeRoot(low,high,&final_root,&final_level,&final_mair) ||
    root!=final_root || level!=final_level || mair!=final_mair ||
    !PbamInspectUsbWrapperObservationPage(low,high))return EFI_DEVICE_ERROR;
 out->mapping_verified=TRUE;return EFI_SUCCESS;
}
