/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#if !defined(PBAM_PHONE_BOOT_RAM_EXPERIMENT) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG phone boot RAM experiment required
#endif
#include "PhoneBootRamPrepare.h"
#include <PiPei.h>
#include <Library/BaseMemoryLib.h>
#include <Library/HobLib.h>
#include <Guid/DxeMemoryProtectionSettings.h>

STATIC EFI_STATUS CheckRoom(CONST PbamOwnedRamPlan *p) {
 EFI_STATUS s=PbamInspectUnpublishedRamHobs(p);if(EFI_ERROR(s))return s;
 /* The preceding bounded walk validates the whole HOB chain. Refuse any
  * existing policy instead of adding a second, order-dependent NX policy. */
 if(GetFirstGuidHob(&gDxeMemoryProtectionSettingsGuid))return EFI_ALREADY_STARTED;
 EFI_HOB_HANDOFF_INFO_TABLE *h=GetHobList();
 /* Reserve resource + allocation + NX policy before destructive access.
  * No allocator/other HOB writer may run concurrently.
  */
 UINTN needed=sizeof(EFI_HOB_RESOURCE_DESCRIPTOR)+sizeof(EFI_HOB_MEMORY_ALLOCATION)+
   ALIGN_VALUE(sizeof(EFI_HOB_GUID_TYPE)+sizeof(DXE_MEMORY_PROTECTION_SETTINGS),8);
 return h->EfiFreeMemoryTop-h->EfiFreeMemoryBottom<needed?
   EFI_OUT_OF_RESOURCES:EFI_SUCCESS;
}
STATIC BOOLEAN SameRam(CONST PbamOwnedRamPlan *a,CONST PbamOwnedRamPlan *b) {
 return a->owned.base==b->owned.base && a->owned.end==b->owned.end &&
  a->arena.base==b->arena.base && a->arena.end==b->arena.end &&
  a->fdt_base==b->fdt_base && a->fdt_bytes==b->fdt_bytes;
}
STATIC BOOLEAN SamePlan(CONST PbamPhoneBootRamPlan *a,CONST PbamPhoneBootRamPlan *b) {
 return SameRam(&a->Ram,&b->Ram) &&
  a->Image.base==b->Image.base && a->Image.end==b->Image.end &&
  a->CandidatesChecked==b->CandidatesChecked;
}
EFI_STATUS PbamPreparePhoneBootRam(CONST VOID *dt,UINTN bytes,UINT64 phys,
 Span image,CONST Span *live,unsigned count,Span arena,PbamCarrierNative *native,
 PbamPhoneRamPreparation *out) {
 if(!out)return EFI_INVALID_PARAMETER;
 ZeroMem(out,sizeof *out);
 if(!native)return EFI_INVALID_PARAMETER;
 EFI_STATUS s=PbamCarrierNativeContinue(native);if(EFI_ERROR(s))return s;
 s=PbamPlanPhoneBootRam(dt,bytes,phys,image,live,count,arena,&out->Plan);
 if(EFI_ERROR(s))return s;
 out->Stage=PbamPhoneRamPlanned;
 s=CheckRoom(&out->Plan.Ram);if(EFI_ERROR(s))return s;
 s=PbamMapPhoneBootRamForTest(&out->Plan,native);if(EFI_ERROR(s))return s;
 out->Stage=PbamPhoneRamMapped;
 PbamCarrierTestOps ops={native,PbamCarrierNativeAccess,PbamCarrierNativeContinue};
 s=PbamTestPhoneBootRam(out->Plan.Ram.owned,&ops,&out->Test);
 if(EFI_ERROR(s))return s;
 out->Stage=PbamPhoneRamTested;
 /* Recompute from the stable current-boot tree and live inputs. Never let a
  * previously successful geometry calculation substitute for revalidation.
  */
 PbamPhoneBootRamPlan current;
 s=PbamPlanPhoneBootRam(dt,bytes,phys,image,live,count,arena,&current);
 if(EFI_ERROR(s))return s;
 if(!SamePlan(&current,&out->Plan))return EFI_COMPROMISED_DATA;
 if(out->Test.CompletedPasses!=PBAM_PHONE_BOOT_RAM_PASSES ||
    out->Test.WrittenBytes!=PBAM_PHONE_BOOT_RAM_BYTES*PBAM_PHONE_BOOT_RAM_PASSES ||
    out->Test.VerifiedBytes!=PBAM_PHONE_BOOT_RAM_BYTES*PBAM_PHONE_BOOT_RAM_PASSES ||
    out->Test.FaultAddress || out->Test.Expected || out->Test.Observed)return EFI_COMPROMISED_DATA;
 s=PbamCarrierNativeAccess(native,current.Ram.owned);if(EFI_ERROR(s))return s;
 s=CheckRoom(&current.Ram);if(EFI_ERROR(s))return s;
 /* Publication itself never tests or establishes ownership. The checks above
  * must have succeeded under the caller's independently satisfied contract.
  */
 Span busy[57];for(unsigned i=0;i<count;i++)busy[i]=live[i];busy[count]=image;
 PbamOwnedRamPlan published;
 s=PbamPublishOwnedRam(dt,bytes,phys,current.Ram.owned,busy,count+1,arena,&published);
 if(EFI_ERROR(s))return s;
 out->Stage=PbamPhoneRamPublished;
 if(!SameRam(&published,&current.Ram))return EFI_COMPROMISED_DATA;
 s=PbamValidateOwnedRamHobs(&published);if(EFI_ERROR(s))return s;
 EFI_HOB_HANDOFF_INFO_TABLE *h=GetHobList();
 UINTN allocation_at=h->EfiEndOfHobList;
 BuildMemoryAllocationHob(published.owned.base,published.owned.end-published.owned.base,
  EfiBootServicesData);
 EFI_HOB_MEMORY_ALLOCATION *allocation=(VOID *)allocation_at;
 if(h->EfiEndOfHobList!=allocation_at+sizeof *allocation ||
    allocation->Header.HobType!=EFI_HOB_TYPE_MEMORY_ALLOCATION ||
    allocation->Header.HobLength!=sizeof *allocation || allocation->Header.Reserved ||
    allocation->AllocDescriptor.MemoryBaseAddress!=published.owned.base ||
    allocation->AllocDescriptor.MemoryLength!=published.owned.end-published.owned.base ||
    allocation->AllocDescriptor.MemoryType!=EfiBootServicesData)
  return EFI_COMPROMISED_DATA;
 /* Match the established NX bootstrap pattern, without making the new RAM
  * executable or importing any QEMU ownership/address/late-release fixture.
  */
 DXE_MEMORY_PROTECTION_SETTINGS settings;
 ZeroMem(&settings,sizeof settings);
 settings.StructVersion=DXE_MEMORY_PROTECTION_SETTINGS_CURRENT_VERSION;
 settings.NxProtectionPolicy.Fields.EfiLoaderData=1;
 settings.NxProtectionPolicy.Fields.EfiBootServicesData=1;
 settings.NxProtectionPolicy.Fields.EfiRuntimeServicesData=1;
 settings.NxProtectionPolicy.Fields.EfiConventionalMemory=1;
 settings.ImageProtectionPolicy.Fields.ProtectImageFromFv=1;
 settings.ImageProtectionPolicy.Fields.ProtectImageFromUnknown=1;
 settings.ImageProtectionPolicy.Fields.RaiseErrorIfProtectionFails=1;
 settings.InstallMemoryAttributeProtocol=TRUE;
 UINTN policy_at=h->EfiEndOfHobList;
 VOID *policy=BuildGuidDataHob(&gDxeMemoryProtectionSettingsGuid,&settings,sizeof settings);
 if(!policy)return EFI_OUT_OF_RESOURCES;
 EFI_HOB_GUID_TYPE *guid=(VOID *)policy_at;
 UINTN policy_size=ALIGN_VALUE(sizeof *guid+sizeof settings,8);
 if((UINTN)policy!=policy_at+sizeof *guid ||
    h->EfiEndOfHobList!=policy_at+policy_size ||
    h->EfiFreeMemoryBottom!=h->EfiEndOfHobList+sizeof(EFI_HOB_GENERIC_HEADER) ||
    guid->Header.HobType!=EFI_HOB_TYPE_GUID_EXTENSION ||
    guid->Header.HobLength!=policy_size || guid->Header.Reserved ||
    !CompareGuid(&guid->Name,&gDxeMemoryProtectionSettingsGuid) ||
    CompareMem(policy,&settings,sizeof settings))return EFI_COMPROMISED_DATA;
 out->Stage=PbamPhoneRamHeld;
 return PbamCarrierNativeContinue(native);
}
