/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Read-only current-boot HOB topology inspection. This establishes provenance
 * consistency only; it does not establish physical DDR/DMA ownership.
 */
#if !defined(PBAM_PHONE_BOOT_RAM_EXPERIMENT) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG phone RAM experiment required
#endif
#include <PiDxe.h>
#include <Guid/DxeMemoryProtectionSettings.h>
#include <Library/BaseMemoryLib.h>
#include <Library/HobLib.h>
#include "../../Sec/BoardLayout.h"
#include "PhoneBootRamHandoff.h"
STATIC CONST EFI_GUID HandoffGuid=PBAM_PHONE_RAM_HANDOFF_GUID;
STATIC BOOLEAN HandoffOverlap(Span a,Span b){return a.base<b.end && b.base<a.end;}
STATIC BOOLEAN Range(Span a){return a.base && a.end>a.base && a.end<=0x100000000ULL && !((a.base|a.end)&4095);}
STATIC BOOLEAN Policy(CONST DXE_MEMORY_PROTECTION_SETTINGS *p){
 return p->StructVersion==DXE_MEMORY_PROTECTION_SETTINGS_CURRENT_VERSION &&
  p->NxProtectionPolicy.Fields.EfiLoaderData && p->NxProtectionPolicy.Fields.EfiBootServicesData &&
  p->NxProtectionPolicy.Fields.EfiRuntimeServicesData && p->NxProtectionPolicy.Fields.EfiConventionalMemory &&
  p->ImageProtectionPolicy.Fields.ProtectImageFromFv && p->ImageProtectionPolicy.Fields.ProtectImageFromUnknown &&
  p->ImageProtectionPolicy.Fields.RaiseErrorIfProtectionFails && p->InstallMemoryAttributeProtocol;
}
/* DXE copies HOBs without rebasing PHIT's original addresses. Compute a bounded
 * offset from that original SEC list; never follow EfiEndOfHobList directly.
 * Held RAM cannot contain the relocated list or any DXE input/allocation.
 */
EFI_STATUS PbamInspectPhoneRamHandoff(CONST VOID *list,PbamPhoneRamHandoff *out){
 if(!out)return EFI_INVALID_PARAMETER;
 ZeroMem(out,sizeof *out);
 UINTN start=(UINTN)list;
 if((start&7) || start<SEC_ARENA_BASE || start>SEC_TOP-SEC_STACK_SIZE-sizeof(EFI_HOB_HANDOFF_INFO_TABLE))
  return EFI_ACCESS_DENIED;
 CONST EFI_HOB_HANDOFF_INFO_TABLE *hit=list;
 if(hit->Header.HobType!=EFI_HOB_TYPE_HANDOFF || hit->Header.HobLength!=sizeof *hit || hit->Header.Reserved ||
  hit->Version!=EFI_HOB_HANDOFF_TABLE_VERSION || hit->EfiMemoryBottom!=SEC_ARENA_BASE || hit->EfiMemoryTop!=SEC_TOP ||
  hit->EfiEndOfHobList<SEC_ARENA_BASE+sizeof *hit || hit->EfiEndOfHobList>SEC_ARENA_BASE+SIZE_1MB-8 ||
  (hit->EfiEndOfHobList&7) || hit->EfiFreeMemoryBottom!=hit->EfiEndOfHobList+8 ||
  hit->EfiFreeMemoryTop<hit->EfiFreeMemoryBottom || hit->EfiFreeMemoryTop>SEC_TOP-SEC_STACK_SIZE)
  return EFI_COMPROMISED_DATA;
 UINTN end=start+(UINTN)(hit->EfiEndOfHobList-SEC_ARENA_BASE);
 if(end>SEC_TOP-SEC_STACK_SIZE-8)return EFI_COMPROMISED_DATA;
 unsigned handoffs=0,policies=0;
 /* First pass validates every record before using payload ranges. */
 for(UINTN at=start;;){
  EFI_HOB_GENERIC_HEADER *h=(VOID *)at;
  if(h->Reserved || h->HobLength<8 || (h->HobLength&7) || h->HobLength>end+8-at)return EFI_COMPROMISED_DATA;
  if(at==end){if(h->HobType!=EFI_HOB_TYPE_END_OF_HOB_LIST || h->HobLength!=8)return EFI_COMPROMISED_DATA;break;}
  if(h->HobType==EFI_HOB_TYPE_END_OF_HOB_LIST || (h->HobType==EFI_HOB_TYPE_HANDOFF && at!=start) ||
   h->HobLength>end-at)return EFI_COMPROMISED_DATA;
  if(h->HobType==EFI_HOB_TYPE_GUID_EXTENSION){
   if(h->HobLength<sizeof(EFI_HOB_GUID_TYPE))return EFI_COMPROMISED_DATA;
   EFI_HOB_GUID_TYPE *g=(VOID *)h;
   if(CompareGuid(&g->Name,&HandoffGuid)){
    if(++handoffs!=1 || h->HobLength!=ALIGN_VALUE(sizeof *g+sizeof *out,8))return EFI_COMPROMISED_DATA;
    CopyMem(out,GET_GUID_HOB_DATA(g),sizeof *out);
   }else if(CompareGuid(&g->Name,&gDxeMemoryProtectionSettingsGuid)){
    if(++policies!=1 || h->HobLength!=ALIGN_VALUE(sizeof *g+sizeof(DXE_MEMORY_PROTECTION_SETTINGS),8) ||
     !Policy(GET_GUID_HOB_DATA(g)))return EFI_ACCESS_DENIED;
   }
  }
  at+=h->HobLength;
 }
 Span run=out->Run;
 if(handoffs!=1 || policies!=1 || out->Version!=1 || out->Bytes!=sizeof *out ||
  !Range(run) || !Range(out->Image) || !Range(out->Arena) ||
  out->Arena.base!=SEC_ARENA_BASE || out->Arena.end!=SEC_TOP ||
  run.end-run.base!=PBAM_PHONE_BOOT_RAM_BYTES || (run.base&(SIZE_2MB-1)) ||
  run.base<PBAM_PHONE_BOOT_RAM_FLOOR || run.end>PBAM_PHONE_BOOT_RAM_CEILING-4096 ||
  HandoffOverlap((Span){run.base-4096,run.end+4096},out->Image) || HandoffOverlap(run,out->Arena) ||
  out->Fdt<SEC_ARENA_BASE || (out->Fdt&4095) || out->FdtBytes<40 || out->FdtBytes>SIZE_2MB ||
  out->Fdt>=SEC_TOP-SEC_STACK_SIZE || out->FdtBytes>SEC_TOP-SEC_STACK_SIZE-out->Fdt ||
  !out->Epoch.Before || out->Epoch.Deadline<=out->Epoch.Before ||
  out->Epoch.Deadline-out->Epoch.Before!=PBAM_GUARD_EPOCH_TICKS ||
  out->Epoch.After<out->Epoch.Before || out->Epoch.After>=out->Epoch.Deadline ||
  out->PreparedAt<out->Epoch.After || out->PreparedAt>=out->Epoch.Deadline)return EFI_ACCESS_DENIED;
 unsigned resources=0,allocations=0;EFI_GUID zero={0};
 for(UINTN at=start;at<end;){
  EFI_HOB_GENERIC_HEADER *h=(VOID *)at;
  if(h->HobType==EFI_HOB_TYPE_RESOURCE_DESCRIPTOR){
   if(h->HobLength!=sizeof(EFI_HOB_RESOURCE_DESCRIPTOR))return EFI_COMPROMISED_DATA;
   EFI_HOB_RESOURCE_DESCRIPTOR *r=(VOID *)h;
   if(!r->ResourceLength || r->PhysicalStart>MAX_UINT64-r->ResourceLength)return EFI_COMPROMISED_DATA;
   Span s={r->PhysicalStart,r->PhysicalStart+r->ResourceLength};
   if(HandoffOverlap(s,run)){
    if(++resources!=1 || s.base!=run.base || s.end!=run.end ||
     r->ResourceType!=EFI_RESOURCE_SYSTEM_MEMORY || r->ResourceAttribute!=0x2007 ||
     !CompareGuid(&r->Owner,&zero))return EFI_ACCESS_DENIED;
   }
  }else if(h->HobType==EFI_HOB_TYPE_MEMORY_ALLOCATION){
   if(h->HobLength<sizeof(EFI_HOB_MEMORY_ALLOCATION))return EFI_COMPROMISED_DATA;
   EFI_HOB_MEMORY_ALLOCATION *a=(VOID *)h;UINT64 b=a->AllocDescriptor.MemoryBaseAddress,n=a->AllocDescriptor.MemoryLength;
   if(!n || b>MAX_UINT64-n || a->AllocDescriptor.MemoryType>=EfiMaxMemoryType)return EFI_COMPROMISED_DATA;
   if(HandoffOverlap((Span){b,b+n},run)){
    if(++allocations!=1 || b!=run.base || n!=run.end-run.base || h->HobLength!=sizeof *a ||
     a->AllocDescriptor.MemoryType!=EfiBootServicesData || !CompareGuid(&a->AllocDescriptor.Name,&zero))
     return EFI_ACCESS_DENIED;
   }
  }
  at+=h->HobLength;
 }
 return resources==1 && allocations==1?EFI_SUCCESS:EFI_ACCESS_DENIED;
}
