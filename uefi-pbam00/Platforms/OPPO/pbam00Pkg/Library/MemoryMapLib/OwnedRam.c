#include "OwnedRam.h"
#include <PiPei.h>
#include <Guid/FdtHob.h>
#include <Library/BaseMemoryLib.h>
#include <libfdt.h>
#include <Library/HobLib.h>
#include <Library/PrePiLib.h>
#define RAM_ATTRIBUTES (EFI_RESOURCE_ATTRIBUTE_PRESENT | EFI_RESOURCE_ATTRIBUTE_INITIALIZED | \
 EFI_RESOURCE_ATTRIBUTE_TESTED | EFI_RESOURCE_ATTRIBUTE_WRITE_BACK_CACHEABLE)
STATIC BOOLEAN Range(UINT64 a,UINT64 n){return n && a+n>a;}
STATIC BOOLEAN Overlap(UINT64 a,UINT64 n,UINT64 b,UINT64 z){return a<b+z && b<a+n;}
STATIC BOOLEAN Geometry(CONST PbamOwnedRamPlan *p){
 return p && p->owned.base>=0x10000000ULL && p->owned.end>p->owned.base &&
  p->owned.end<=0xffc00000ULL && p->owned.end-p->owned.base<=SIZE_512MB &&
  !((p->owned.base|p->owned.end)&EFI_PAGE_MASK) &&
  p->arena.base && p->arena.end>p->arena.base && p->arena.end<=0x100000000ULL &&
  p->arena.end-p->arena.base>=EFI_PAGE_SIZE && !((p->arena.base|p->arena.end)&EFI_PAGE_MASK) &&
  !Overlap(p->owned.base,p->owned.end-p->owned.base,p->arena.base,p->arena.end-p->arena.base) &&
  p->fdt_base && !(p->fdt_base&7) && p->fdt_base<0x100000000ULL &&
  p->fdt_bytes>=40 && p->fdt_bytes<=SIZE_2MB && p->fdt_bytes<=0x100000000ULL-p->fdt_base &&
  !Overlap(p->owned.base,p->owned.end-p->owned.base,p->fdt_base,p->fdt_bytes);
}
/* No unbounded HOB traversal until all record and PHIT bounds are checked. */
STATIC EFI_STATUS Check(CONST PbamOwnedRamPlan *p,BOOLEAN Published){
 if(!Geometry(p))return EFI_INVALID_PARAMETER;
 EFI_HOB_HANDOFF_INFO_TABLE *hit=GetHobList();
 if((UINTN)hit!=p->arena.base)return EFI_ACCESS_DENIED;
 if(hit->Header.HobType!=EFI_HOB_TYPE_HANDOFF || hit->Header.HobLength!=sizeof *hit ||
  hit->Header.Reserved || hit->Version!=EFI_HOB_HANDOFF_TABLE_VERSION ||
  hit->EfiMemoryBottom!=p->arena.base || hit->EfiMemoryTop!=p->arena.end ||
  hit->EfiEndOfHobList<p->arena.base+sizeof *hit ||
  hit->EfiEndOfHobList>p->arena.end-sizeof(EFI_HOB_GENERIC_HEADER) ||
  hit->EfiEndOfHobList-p->arena.base>SIZE_1MB || (hit->EfiEndOfHobList&7) ||
  hit->EfiFreeMemoryBottom!=hit->EfiEndOfHobList+sizeof(EFI_HOB_GENERIC_HEADER) ||
  hit->EfiFreeMemoryTop<hit->EfiFreeMemoryBottom || hit->EfiFreeMemoryTop>p->arena.end ||
  (hit->EfiFreeMemoryTop&7))return EFI_COMPROMISED_DATA;
 if(Overlap(p->fdt_base,p->fdt_bytes,p->arena.base,hit->EfiFreeMemoryTop-p->arena.base))return EFI_ACCESS_DENIED;
 unsigned resources=0,trees=0;BOOLEAN protected_tree=FALSE,conflict=FALSE;
 for(UINTN at=(UINTN)hit;;){
  EFI_HOB_GENERIC_HEADER *h=(VOID *)at;
  if(h->Reserved || h->HobLength<sizeof *h || (h->HobLength&7))return EFI_COMPROMISED_DATA;
  if(at==hit->EfiEndOfHobList){
   if(h->HobType!=EFI_HOB_TYPE_END_OF_HOB_LIST || h->HobLength!=sizeof *h)return EFI_COMPROMISED_DATA;
   break;
  }
  if(h->HobType==EFI_HOB_TYPE_END_OF_HOB_LIST || h->HobLength>hit->EfiEndOfHobList-at ||
     (h->HobType==EFI_HOB_TYPE_HANDOFF && at!=(UINTN)hit))return EFI_COMPROMISED_DATA;
  if(h->HobType==EFI_HOB_TYPE_RESOURCE_DESCRIPTOR){
   EFI_HOB_RESOURCE_DESCRIPTOR *r=(VOID *)h;
   if(h->HobLength<sizeof *r || !Range(r->PhysicalStart,r->ResourceLength))return EFI_COMPROMISED_DATA;
   if(Overlap(r->PhysicalStart,r->ResourceLength,p->owned.base,p->owned.end-p->owned.base)){
    if(r->PhysicalStart==p->owned.base && r->ResourceLength==p->owned.end-p->owned.base &&
       r->ResourceType==EFI_RESOURCE_SYSTEM_MEMORY && r->ResourceAttribute==RAM_ATTRIBUTES)resources++;
    else conflict=TRUE;
   }
  }else if(h->HobType==EFI_HOB_TYPE_MEMORY_ALLOCATION){
   EFI_HOB_MEMORY_ALLOCATION *a=(VOID *)h;
   if(h->HobLength<sizeof *a || !Range(a->AllocDescriptor.MemoryBaseAddress,a->AllocDescriptor.MemoryLength) ||
      a->AllocDescriptor.MemoryType>=EfiMaxMemoryType)return EFI_COMPROMISED_DATA;
   UINT64 base=a->AllocDescriptor.MemoryBaseAddress,size=a->AllocDescriptor.MemoryLength;
   if(Overlap(base,size,p->owned.base,p->owned.end-p->owned.base))conflict=TRUE;
   if(p->fdt_base>=base && p->fdt_base<base+size && p->fdt_bytes<=base+size-p->fdt_base &&
      (a->AllocDescriptor.MemoryType==EfiBootServicesData || a->AllocDescriptor.MemoryType==EfiReservedMemoryType))protected_tree=TRUE;
  }else if(h->HobType==EFI_HOB_TYPE_GUID_EXTENSION){
   EFI_HOB_GUID_TYPE *g=(VOID *)h;
   if(h->HobLength<sizeof *g)return EFI_COMPROMISED_DATA;
   if(CompareGuid(&g->Name,&gFdtHobGuid)){
    if(GET_GUID_HOB_DATA_SIZE(g)!=sizeof(UINT64) || CompareMem(GET_GUID_HOB_DATA(g),&p->fdt_base,sizeof(UINT64)))return EFI_COMPROMISED_DATA;
    trees++;
   }
  }
  at+=h->HobLength;
 }
 if(conflict || resources>1)return EFI_ACCESS_DENIED;
 if(trees>1)return EFI_COMPROMISED_DATA;
 if(trees!=1 || !protected_tree)return EFI_NOT_READY;
 if(Published)return resources==1?EFI_SUCCESS:EFI_NOT_READY;
 return resources?EFI_ALREADY_STARTED:EFI_SUCCESS;
}
EFI_STATUS PbamValidateOwnedRamHobs(CONST PbamOwnedRamPlan *p){return Check(p,TRUE);}
EFI_STATUS PbamInspectUnpublishedRamHobs(CONST PbamOwnedRamPlan *p){
 EFI_STATUS s=Check(p,FALSE);if(EFI_ERROR(s))return s;
 EFI_HOB_HANDOFF_INFO_TABLE *h=GetHobList();
 return h->EfiFreeMemoryTop-h->EfiFreeMemoryBottom<sizeof(EFI_HOB_RESOURCE_DESCRIPTOR)?EFI_OUT_OF_RESOURCES:EFI_SUCCESS;
}
EFI_STATUS PbamPublishOwnedRam(CONST VOID *dt,UINTN bytes,UINT64 fdt_phys,
 Span owned,CONST Span *live,unsigned count,Span arena,PbamOwnedRamPlan *out){
 if(!out)return EFI_INVALID_PARAMETER;
 ZeroMem(out,sizeof *out);
 PbamOwnedRamPlan plan={owned,arena,fdt_phys,bytes};
 if(!Geometry(&plan) || !dt || !live || !count || count>60)return EFI_INVALID_PARAMETER;
 Span busy[63];for(unsigned i=0;i<count;i++)busy[i]=live[i];
 busy[count]=arena;busy[count+1]=(Span){0x8f600000ULL,0x90000000ULL};
 busy[count+2]=(Span){0xa0100000ULL,0xbff00000ULL};
 /* Existing board/FDT/static exclusion rules remain authoritative. */
 if(PbamCheckHandoff(dt,(unsigned)bytes,fdt_phys,busy,count+3,owned.base,owned.end-owned.base)!=PBAM_OK)
  return EFI_ACCESS_DENIED;
 /* Require the precise current tree extent; no rounded or stale plan bytes. */
 if(bytes!=fdt_totalsize(dt))return EFI_INVALID_PARAMETER;
 EFI_STATUS status=Check(&plan,FALSE);if(EFI_ERROR(status))return status;
 EFI_HOB_HANDOFF_INFO_TABLE *hit=GetHobList();
 if(hit->EfiFreeMemoryTop-hit->EfiFreeMemoryBottom<sizeof(EFI_HOB_RESOURCE_DESCRIPTOR))return EFI_OUT_OF_RESOURCES;
 EFI_HOB_RESOURCE_DESCRIPTOR *r=CreateHob(EFI_HOB_TYPE_RESOURCE_DESCRIPTOR,sizeof *r);
 if(!r)return EFI_OUT_OF_RESOURCES;
 ZeroMem(&r->Owner,sizeof r->Owner);r->ResourceType=EFI_RESOURCE_SYSTEM_MEMORY;
 r->ResourceAttribute=RAM_ATTRIBUTES;r->PhysicalStart=owned.base;r->ResourceLength=owned.end-owned.base;
 *out=plan;return EFI_SUCCESS;
}
