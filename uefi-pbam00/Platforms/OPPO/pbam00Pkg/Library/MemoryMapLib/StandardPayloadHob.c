#include "StandardPayloadHob.h"
#include <Library/BaseMemoryLib.h>
#include <Library/HobLib.h>
#include <Library/PrePiLib.h>
#include <Guid/FdtHob.h>
STATIC CONST EFI_GUID EntryArgGuid={
  0xdaee82e6,0x8090,0x4e72,{0xbf,0xb9,0x78,0xc1,0x3c,0xd4,0xe3,0x59}
};
STATIC BOOLEAN Overlaps(UINT64 a,UINT64 n,UINT64 b,UINT64 z) {
  return !n || a+n<=a || !z || b+z<=b || (a<b+z && b<a+n);
}
EFI_STATUS PbamPublishStandardPayload(const VOID *dt,UINTN length,UINT64 fdt_phys,
    Span owned,const Span *live,unsigned count,PbamPayloadPlan *out) {
  PbamPayloadPlan plan;
  if (!out) return EFI_INVALID_PARAMETER;
  ZeroMem(out,sizeof *out);
  if (length>MAX_UINT32 || PbamPlanStandardPayload(dt,(unsigned)length,fdt_phys,owned,live,count,&plan)!=PBAM_PAYLOAD_OK)
    return EFI_INVALID_PARAMETER;
  EFI_HOB_HANDOFF_INFO_TABLE *hit=GetHobList();
  if (!hit || hit->Header.HobType!=EFI_HOB_TYPE_HANDOFF ||
      hit->EfiMemoryTop<=hit->EfiMemoryBottom ||
      hit->EfiFreeMemoryTop>hit->EfiMemoryTop ||
      hit->EfiFreeMemoryTop<hit->EfiFreeMemoryBottom ||
      hit->EfiFreeMemoryBottom!=hit->EfiEndOfHobList+sizeof(EFI_HOB_GENERIC_HEADER) ||
      hit->EfiEndOfHobList<hit->EfiMemoryBottom ||
      hit->EfiFreeMemoryBottom<hit->EfiEndOfHobList ||
      hit->EfiEndOfHobList>hit->EfiMemoryTop-sizeof(EFI_HOB_GENERIC_HEADER) ||
      Overlaps(plan.reserved_base,plan.reserved_bytes,hit->EfiMemoryBottom,
               hit->EfiMemoryTop-hit->EfiMemoryBottom)) return EFI_ACCESS_DENIED;
  BOOLEAN protected_tree=FALSE,duplicate=FALSE,conflict=FALSE;
  for (EFI_HOB_GENERIC_HEADER *h=(VOID *)hit;;h=GET_NEXT_HOB(h)) {
    /* Validate before calling any unbounded HobLib traversal. */
    if ((UINTN)h>hit->EfiEndOfHobList || h->HobLength<sizeof *h || (h->HobLength&7))
      return EFI_COMPROMISED_DATA;
    if ((UINTN)h==hit->EfiEndOfHobList) {
      if (h->HobType!=EFI_HOB_TYPE_END_OF_HOB_LIST || h->HobLength!=sizeof *h)
        return EFI_COMPROMISED_DATA;
      break;
    }
    if (h->HobType==EFI_HOB_TYPE_END_OF_HOB_LIST ||
        h->HobLength>hit->EfiEndOfHobList-(UINTN)h) return EFI_COMPROMISED_DATA;
    if (h->HobType==EFI_HOB_TYPE_HANDOFF && (UINTN)h!=(UINTN)hit) return EFI_COMPROMISED_DATA;
    if (h->HobType==EFI_HOB_TYPE_GUID_EXTENSION) {
      EFI_HOB_GUID_TYPE *guid=(VOID *)h;
      if (h->HobLength<sizeof *guid) return EFI_COMPROMISED_DATA;
      if (CompareGuid(&guid->Name,&EntryArgGuid)) duplicate=TRUE;
      if (CompareGuid(&guid->Name,&gFdtHobGuid) &&
          (GET_GUID_HOB_DATA_SIZE(guid)!=sizeof(UINT64) ||
           CompareMem(GET_GUID_HOB_DATA(guid),&fdt_phys,sizeof fdt_phys)))
        return EFI_COMPROMISED_DATA;
    } else if (h->HobType==EFI_HOB_TYPE_RESOURCE_DESCRIPTOR) {
      EFI_HOB_RESOURCE_DESCRIPTOR *res=(VOID *)h;
      if (h->HobLength<sizeof *res) return EFI_COMPROMISED_DATA;
      if (Overlaps(plan.reserved_base,plan.reserved_bytes,res->PhysicalStart,res->ResourceLength)) conflict=TRUE;
    } else if (h->HobType==EFI_HOB_TYPE_MEMORY_ALLOCATION) {
      EFI_HOB_MEMORY_ALLOCATION *alloc=(VOID *)h;
      if (h->HobLength<sizeof *alloc) return EFI_COMPROMISED_DATA;
      UINT64 a=alloc->AllocDescriptor.MemoryBaseAddress,n=alloc->AllocDescriptor.MemoryLength;
      if (Overlaps(plan.reserved_base,plan.reserved_bytes,a,n)) conflict=TRUE;
      if (n && a+n>a && fdt_phys>=a && fdt_phys<a+n && plan.fdt_bytes<=a+n-fdt_phys &&
          (alloc->AllocDescriptor.MemoryType==EfiBootServicesData ||
           alloc->AllocDescriptor.MemoryType==EfiReservedMemoryType)) protected_tree=TRUE;
    }
  }
  if (duplicate) return EFI_ALREADY_STARTED;
  if (conflict) return EFI_ACCESS_DENIED;
  if (!protected_tree) return EFI_NOT_READY;
  enum { Total=sizeof(EFI_HOB_RESOURCE_DESCRIPTOR)+sizeof(EFI_HOB_MEMORY_ALLOCATION)+sizeof(EFI_HOB_GUID_TYPE)+sizeof(UINT64) };
  if (hit->EfiFreeMemoryTop-hit->EfiFreeMemoryBottom<Total) return EFI_OUT_OF_RESOURCES;
  /* One real Mu CreateHob reserves the complete contiguous record set. The
   * resulting HOB headers split that reservation into standard sized records.
   * No partial publication / orphaned HOBs on ordinary capacity failure. */
  UINT8 *block=CreateHob(EFI_HOB_TYPE_RESOURCE_DESCRIPTOR,Total);
  if (!block) return EFI_OUT_OF_RESOURCES;
  ZeroMem(block,Total);
  EFI_HOB_RESOURCE_DESCRIPTOR *res=(VOID *)block;
  res->Header.HobType=EFI_HOB_TYPE_RESOURCE_DESCRIPTOR;res->Header.HobLength=sizeof *res;
  res->ResourceType=EFI_RESOURCE_MEMORY_RESERVED;
  res->ResourceAttribute=EFI_RESOURCE_ATTRIBUTE_PRESENT|EFI_RESOURCE_ATTRIBUTE_INITIALIZED|EFI_RESOURCE_ATTRIBUTE_WRITE_BACK_CACHEABLE;
  res->PhysicalStart=plan.reserved_base;res->ResourceLength=plan.reserved_bytes;
  EFI_HOB_MEMORY_ALLOCATION *alloc=(VOID *)(block+sizeof *res);
  alloc->Header.HobType=EFI_HOB_TYPE_MEMORY_ALLOCATION;alloc->Header.HobLength=sizeof *alloc;
  alloc->AllocDescriptor.MemoryBaseAddress=plan.reserved_base;
  alloc->AllocDescriptor.MemoryLength=plan.reserved_bytes;alloc->AllocDescriptor.MemoryType=EfiReservedMemoryType;
  EFI_HOB_GUID_TYPE *arg=(VOID *)((UINT8 *)alloc+sizeof *alloc);
  arg->Header.HobType=EFI_HOB_TYPE_GUID_EXTENSION;arg->Header.HobLength=sizeof *arg+sizeof(UINT64);
  CopyMem(&arg->Name,&EntryArgGuid,sizeof EntryArgGuid);
  CopyMem(GET_GUID_HOB_DATA(arg),&fdt_phys,sizeof fdt_phys);
  *out=plan;return EFI_SUCCESS;
}
