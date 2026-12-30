/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * QEMU FIXTURE ONLY: the harness loads the whole Image into exclusively owned
 * synthetic RAM before SEC; secondaries are parked and no DMA is programmed.
 * This is NOT a PBAM00 ownership/initialized-prefix provider or deployable code.
 * Real phone lifecycle evidence MUST replace this fixture before deployment.
 */
#if !defined(PBAM_QEMU_CARRIER_RAM_TEST) || !defined(PBAM_CARRIER_CPU_ROOTS) || !defined(PBAM_CARRIER_FRESH_CONTEXT) || defined(MDEPKG_NDEBUG)
#error Explicit QEMU-only DEBUG CPU-retired fresh-context fixture required
#endif
#include <PiPei.h>
#include <Library/ArmMmuLib.h>
#include <Library/BaseMemoryLib.h>
#include "BoardLayout.h"
#include "CarrierFreshContextSec.h"
#define MARK __attribute__((noinline,noclone,used))
MARK EFI_STATUS PbamModelCarrierMapped(PbamFreshCarrierContext *C,PbamCarrierReclaimPlan *P){
 __asm__ volatile(""::"r"(P):"memory");return PbamCarrierNativeContinue(&C->Native);
}
MARK EFI_STATUS PbamModelCarrierPublished(PbamFreshCarrierContext *C,PbamCarrierHobPlan *P){
 __asm__ volatile(""::"r"(P):"memory");return PbamCarrierNativeContinue(&C->Native);
}
MARK EFI_STATUS PbamModelCarrierTested(PbamFreshCarrierContext *C,PbamCarrierTestResult *P){
 __asm__ volatile(""::"r"(P):"memory");return PbamCarrierNativeContinue(&C->Native);
}
MARK EFI_STATUS PbamModelTestCarrierPages(PbamFreshCarrierContext *C){
 if(!C || C->Image.base!=0x10080000 || C->Image.end!=0x13400000 || C->RetainedCount!=24 ||
  C->Arena.base!=SEC_ARENA_BASE || C->Arena.end!=SEC_TOP)return EFI_INVALID_PARAMETER;
 /* Whole-prefix initialization is a QEMU loader fixture fact, NOT inferred
  * from an Image header, pattern witness, FDT hole, user bit or numeric plan. */
 Phys initialized=C->Image.end-C->Image.base;
 PbamCarrierReclaimPlan plan;
 if(PbamPlanBootCarrierReclaim(C->Image,initialized,C->Retained,C->RetainedCount,&plan)!=PBAM_CARRIER_OK || !plan.count)return EFI_ACCESS_DENIED;
 EFI_STATUS s=PbamCarrierNativeContinue(&C->Native);if(EFI_ERROR(s))return s;
 for(unsigned i=0;i<plan.count;i++){
  Span run=plan.runs[i];
  /* NativeAccess intentionally accepts only L3 pages. Whole-run mapping may
   * generate valid 2MiB blocks; do not weaken its validator to accommodate that.
   * Page-granular requests force the real Mu mapper to build owned L3 tables. */
  for(UINT64 page=run.base;page<run.end;page+=EFI_PAGE_SIZE){
   s=PbamCarrierNativeContinue(&C->Native);if(EFI_ERROR(s))return s;
   s=ArmSetMemoryAttributes(page,EFI_PAGE_SIZE,EFI_MEMORY_WB|EFI_MEMORY_XP,0);if(EFI_ERROR(s))return s;
  }
  s=PbamCarrierNativeAccess(&C->Native,run);if(EFI_ERROR(s))return s;
 }
 s=PbamModelCarrierMapped(C,&plan);if(EFI_ERROR(s))return s;
 PbamCarrierHobPlan hobs;
 s=PbamPublishBootCarrierHobs((VOID *)(UINTN)C->ResourceFdt,C->FdtBytes,C->ResourceFdt,C->Image,initialized,
  C->Retained,C->RetainedCount,C->Arena,C->Head,&hobs);if(EFI_ERROR(s))return s;
 if(CompareMem(&plan,&hobs.reclaim,sizeof plan))return EFI_COMPROMISED_DATA;
 s=PbamModelCarrierPublished(C,&hobs);if(EFI_ERROR(s))return s;
 PbamCarrierTestOps ops={&C->Native,PbamCarrierNativeAccess,PbamCarrierNativeContinue};
 PbamCarrierTestResult result;
 s=PbamTestBootCarrierHobs((VOID *)(UINTN)C->ResourceFdt,C->FdtBytes,C->ResourceFdt,C->Image,initialized,
  C->Retained,C->RetainedCount,C->Arena,C->Head,&ops,&result);if(EFI_ERROR(s))return s;
 if(result.CompletedPasses!=5 || !result.PromotedResources || result.WrittenBytes!=5*plan.bytes ||
  result.VerifiedBytes!=5*plan.bytes)return EFI_COMPROMISED_DATA;
 return PbamModelCarrierTested(C,&result);
}
