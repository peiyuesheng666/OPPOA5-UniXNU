/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Unselected, build-only experimental SEC integration. No phone qualification:
 * normal HLOS initialized/exclusive RAM and DMA handoff remain prerequisites.
 * Retains the complete Image and holds all added RAM as NX data. A separate
 * real DXE consumer checks current-boot provenance and releases it later.
 */
#if !defined(PBAM_PHONE_BOOT_RAM_EXPERIMENT) || \
    !defined(PBAM_CARRIER_FRESH_CONTEXT) || \
    !defined(PBAM_CARRIER_CPU_ROOTS) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG fresh-context phone RAM experiment required
#endif
#include "CarrierFreshContextSec.h"
#include "../Library/MemoryMapLib/PhoneBootRamPrepare.h"
#include "../Tests/CarrierPhoneLoaderDxe/PhoneLoaderJournal.h"
#include "../Library/MemoryMapLib/PhoneBootRamHandoff.h"
#include "../Library/MemoryMapLib/NativeImageRun.h"
#include "../Library/MemoryMapLib/CarrierImageHandoff.h"
#include "NativeImageBoundConfig.h"
#include <Library/HobLib.h>
#include <Library/BaseMemoryLib.h>
EFI_STATUS PbamCheckPhoneRamCurrentBoot(PbamFreshCarrierContext *Context,UINT32 *Summary);
STATIC CONST EFI_GUID HandoffGuid=PBAM_PHONE_RAM_HANDOFF_GUID;
EFI_STATUS PbamPreparePhoneRamFromFreshContext(PbamFreshCarrierContext *context) {
 if(!context || context->Version!=1 || context->Bytes!=sizeof *context ||
    context->RetainedCount>56)return EFI_INVALID_PARAMETER;
 PbamPhoneRamHandoff handoff;ZeroMem(&handoff,sizeof handoff);
 CONST volatile unsigned *log=(VOID *)(UINTN)BOARD_LOG;
 CONST PbamImageBuild expected=PBAM_IMAGE_BUILD_EXPECTED;
 if(!PbamBindNativeImageRun(log,context->OriginalFdt,(unsigned)context->FdtBytes,context->Slot,
   PBAM_CARRIER_IMAGE_CONSUME_STAGE,&expected,&handoff.Binding))return EFI_ACCESS_DENIED;
 /* Repeat necessary observations in THIS boot; never consume the old
  * lifecycle journal as a current ownership grant. Deployment remains gated
  * on initialized, exclusive HLOS DDR and the complete relevant DMA contract.
  */
 UINT32 observed=0;
 EFI_STATUS preflight=PbamCheckPhoneRamCurrentBoot(context,&observed);
 if(EFI_ERROR(preflight)){PhoneLoaderEvent(76,preflight,observed);return preflight;}
 PbamPhoneRamPreparation prepared;
 EFI_STATUS s=PbamPreparePhoneBootRam(
  (CONST VOID *)(UINTN)context->ResourceFdt,context->FdtBytes,context->ResourceFdt,
  context->Image,context->Retained,context->RetainedCount,context->Arena,
  &context->Native,&prepared);
 /* The entire output is initialized even on early failure. Status/stage is
  * actual evidence only when this row is bound to a fresh phone transaction.
  * A compiled call and a host result never constitute phone execution.
  */
 PhoneLoaderEvent(74,s,(UINT32)prepared.Stage|(observed&~255u));
 if(EFI_ERROR(s))return s;
 if(prepared.Stage!=PbamPhoneRamHeld)return EFI_COMPROMISED_DATA;
 if(GetFirstGuidHob(&HandoffGuid))return EFI_ALREADY_STARTED;
 EFI_HOB_HANDOFF_INFO_TABLE *hit=GetHobList();
 UINTN size=ALIGN_VALUE(sizeof(EFI_HOB_GUID_TYPE)+sizeof handoff,8);
 if(hit->EfiFreeMemoryTop-hit->EfiFreeMemoryBottom<size)return EFI_OUT_OF_RESOURCES;
 handoff.Version=1;handoff.Bytes=sizeof handoff;
 handoff.Run=prepared.Plan.Ram.owned;handoff.Image=prepared.Plan.Image;handoff.Arena=context->Arena;
 handoff.Fdt=context->ResourceFdt;handoff.FdtBytes=context->FdtBytes;
 handoff.Epoch=context->Epoch;handoff.PreparedAt=context->Native.Last;
 UINTN at=hit->EfiEndOfHobList;
 VOID *data=BuildGuidDataHob(&HandoffGuid,&handoff,sizeof handoff);
 if(!data)return EFI_OUT_OF_RESOURCES;
 EFI_HOB_GUID_TYPE *g=(VOID *)at;
 if((UINTN)data!=at+sizeof *g || hit->EfiEndOfHobList!=at+size ||
  hit->EfiFreeMemoryBottom!=hit->EfiEndOfHobList+8 ||
  g->Header.HobType!=EFI_HOB_TYPE_GUID_EXTENSION || g->Header.HobLength!=size || g->Header.Reserved ||
  !CompareGuid(&g->Name,&HandoffGuid) || CompareMem(data,&handoff,sizeof handoff))return EFI_COMPROMISED_DATA;
 return PbamCarrierNativeContinue(&context->Native);
}
