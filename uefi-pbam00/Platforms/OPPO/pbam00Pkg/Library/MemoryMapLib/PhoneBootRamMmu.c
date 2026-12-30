/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#if !defined(PBAM_PHONE_BOOT_RAM_EXPERIMENT) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG phone boot RAM experiment required
#endif
#include "PhoneBootRamMmu.h"
#include "../../Sec/BoardLayout.h"
#include <Library/ArmMmuLib.h>

STATIC UINT64 Probe(UINT64 address,BOOLEAN write) {
 UINT64 par;
 if(write)__asm__ volatile("at s1e1w,%0"::"r"(address):"memory");
 else __asm__ volatile("at s1e1r,%0"::"r"(address):"memory");
 __asm__ volatile("isb\n mrs %0,par_el1":"=r"(par)::"memory");return par;
}
STATIC BOOLEAN TranslationFault(UINT64 par) {
 /* PAR_EL1.F alone also covers permission/access-flag/external faults.
  * Only stage-1 translation faults (FST 0b000100..000111) qualify as absent.
  * Reject S/PTW faults rather than replacing an inaccessible live mapping.
  */
 UINT64 fst=(par>>1)&0x3f;
 return (par&1) && fst>=4 && fst<=7 && !(par&((1ULL<<8)|(1ULL<<9)));
}
STATIC BOOLEAN Missing(UINT64 page) {
 return TranslationFault(Probe(page,FALSE)) && TranslationFault(Probe(page,TRUE));
}
STATIC BOOLEAN Geometry(CONST PbamPhoneBootRamPlan *p) {
 if(!p)return FALSE;
 Span run=p->Ram.owned,image=p->Image;
 return run.base>=PBAM_PHONE_BOOT_RAM_FLOOR &&
  run.end>run.base && run.end-run.base==PBAM_PHONE_BOOT_RAM_BYTES &&
  run.end<=PBAM_PHONE_BOOT_RAM_CEILING-EFI_PAGE_SIZE &&
  !(run.base&(SIZE_2MB-1)) &&
  p->CandidatesChecked==(run.base-PBAM_PHONE_BOOT_RAM_FLOOR)/SIZE_2MB+1 &&
  p->Ram.arena.base==SEC_ARENA_BASE && p->Ram.arena.end==SEC_TOP &&
  image.base && image.end>image.base && image.end<=0x100000000ULL &&
  !((image.base|image.end)&EFI_PAGE_MASK) &&
  !(image.base<run.end+EFI_PAGE_SIZE && run.base-EFI_PAGE_SIZE<image.end);
}
EFI_STATUS PbamMapPhoneBootRamForTest(CONST PbamPhoneBootRamPlan *p,
 PbamCarrierNative *native) {
 if(!Geometry(p) || !native)return EFI_INVALID_PARAMETER;
 EFI_STATUS s=PbamCarrierNativeContinue(native);if(EFI_ERROR(s))return s;
 s=PbamInspectUnpublishedRamHobs(&p->Ram);if(EFI_ERROR(s))return s;
 Span run=p->Ram.owned;
 /* AT only: do not read a byte of the unowned/uninitialized candidate.
  * Access failures, including both guards, must precede ALL mapping writes.
  */
 for(UINT64 page=run.base-EFI_PAGE_SIZE;page<=run.end;page+=EFI_PAGE_SIZE) {
  if(!Missing(page))return EFI_ACCESS_DENIED;
  if(!(page&0xffff)){s=PbamCarrierNativeContinue(native);if(EFI_ERROR(s))return s;}
 }
 s=PbamCarrierNativeContinue(native);if(EFI_ERROR(s))return s;
 for(UINT64 block=run.base;block<run.end;block+=SIZE_2MB) {
  s=PbamCarrierNativeContinue(native);if(EFI_ERROR(s))return s;
  /* Fixed Mu UpdateRegionMappingRecursive retains an existing table entry.
   * Start with 4KiB to force an L3 table, then map the remaining 511 pages.
   * A single full-span call could create L2 blocks, which the strict native
   * access validator intentionally refuses. Do not weaken that validator.
   */
  s=ArmSetMemoryAttributes(block,EFI_PAGE_SIZE,EFI_MEMORY_WB|EFI_MEMORY_XP,0);
  if(EFI_ERROR(s))return s;
  s=PbamCarrierNativeContinue(native);if(EFI_ERROR(s))return s;
  s=ArmSetMemoryAttributes(block+EFI_PAGE_SIZE,SIZE_2MB-EFI_PAGE_SIZE,
    EFI_MEMORY_WB|EFI_MEMORY_XP,0);
  if(EFI_ERROR(s))return s;
  s=PbamCarrierNativeContinue(native);if(EFI_ERROR(s))return s;
 }
 if(!Missing(run.base-EFI_PAGE_SIZE) || !Missing(run.end))return EFI_DEVICE_ERROR;
 /* Actual bounded page-table walk plus AT read/write probes, not a flag from
  * ArmSetMemoryAttributes. Requires identity, Normal-WB, RW and PXN/UXN.
  */
 s=PbamCarrierNativeAccess(native,run);if(EFI_ERROR(s))return s;
 s=PbamInspectUnpublishedRamHobs(&p->Ram);if(EFI_ERROR(s))return s;
 return PbamCarrierNativeContinue(native);
}
