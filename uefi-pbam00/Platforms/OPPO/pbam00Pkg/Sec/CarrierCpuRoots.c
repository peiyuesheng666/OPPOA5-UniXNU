/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Read-only revalidation of the five explicitly retired primary-EL1 roots and
 * preserved HOB/vector/table roots. Not a complete CPU/AP/DMA lifetime proof.
 */
#if !defined(PBAM_CARRIER_CPU_ROOTS) || !defined(PBAM_CARRIER_FRESH_CONTEXT) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG fresh-context CPU-root retirement profile required
#endif
#include <PiPei.h>
#include "BoardLayout.h"
extern VOID PbamFreshDxeRefuse(VOID);
extern UINT8 PbamSecVectorStorage[];
#define READ(name,out) __asm__ volatile("mrs %0," #name : "=r"(out))
__attribute__((noinline)) EFI_STATUS PbamCheckCarrierCpuRoots(VOID){
 UINT64 el,sel,daif,mpidr,sp,sp0,tpidr0,tpidrro,tpidr1,elr,spsr,vbar,ttbr0,ttbr1;
 READ(CurrentEL,el);if(el!=4)return EFI_UNSUPPORTED;
 READ(SPSel,sel);READ(daif,daif);READ(mpidr_el1,mpidr);
 __asm__ volatile("mov %0,sp":"=r"(sp));
 READ(sp_el0,sp0);READ(tpidr_el0,tpidr0);READ(tpidrro_el0,tpidrro);READ(tpidr_el1,tpidr1);
 READ(elr_el1,elr);READ(spsr_el1,spsr);READ(vbar_el1,vbar);READ(ttbr0_el1,ttbr0);READ(ttbr1_el1,ttbr1);
 if(sel!=1 || daif!=0x3c0 || (mpidr&0xff00ffffffULL) || (sp&15) ||
  sp<SEC_TOP-SEC_STACK_SIZE || sp>=SEC_TOP || sp0 || tpidrro || tpidr1 ||
  tpidr0!=SEC_ARENA_BASE || elr!=(UINTN)PbamFreshDxeRefuse || spsr!=0x3c5 ||
  vbar!=(((UINTN)PbamSecVectorStorage+0x7ff)&~0x7ffULL) ||
  (ttbr0&4095) || ttbr0<SEC_ARENA_BASE || ttbr0>=SEC_TOP-SEC_STACK_SIZE || ttbr1)return EFI_ACCESS_DENIED;
 return EFI_SUCCESS;
}
