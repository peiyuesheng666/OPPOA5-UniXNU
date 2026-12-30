/* EXPERIMENTAL EXPANDED CARRIER PROFILE v2; never selected by default.
 * Separate from fixed stock-size native source; no ownership/copy/DMA proof. */
#include "CarrierImageHob.h"
#include <Library/BaseMemoryLib.h>
#include <Library/HobLib.h>
#include <Library/PrePiLib.h>
#include <Guid/FdtHob.h>

#define IMAGE_RESOURCE_ATTRIBUTES (EFI_RESOURCE_ATTRIBUTE_PRESENT | \
  EFI_RESOURCE_ATTRIBUTE_INITIALIZED | EFI_RESOURCE_ATTRIBUTE_WRITE_BACK_CACHEABLE)
STATIC BOOLEAN ValidRange(UINT64 a,UINT64 n) { return n && a+n>a; }
STATIC BOOLEAN Overlap(UINT64 a,UINT64 n,UINT64 b,UINT64 z) {
  return a<b+z && b<a+n; /* callers validate both spans first */
}
STATIC EFI_STATUS CheckOrReserveCarrierImage(BOOLEAN CheckOnly,const VOID *dt,UINTN length,UINT64 fdt_phys,
    const PbamCarrierImageObservation *observed,const Span *live,unsigned count,
    Span arena,PbamCarrierImagePlan *out) {
  PbamCarrierImagePlan plan;
  if (!out) return EFI_INVALID_PARAMETER;
  ZeroMem(out,sizeof *out);
  if (length>MAX_UINT32 || !PbamCarrierImageObservationValid(observed) ||
      PbamPlanCarrierImageSource(dt,(unsigned)length,fdt_phys,observed->plan.shim.base,
        observed->plan.shim.end,live,count,&plan)!=PBAM_CARRIER_IMAGE_OK ||
      plan.image.base!=observed->plan.image.base || plan.image.end!=observed->plan.image.end)
    return EFI_INVALID_PARAMETER;
  /* Validate the caller's accessible envelope BEFORE dereferencing PHIT. */
  if (!arena.base || arena.end<=arena.base || arena.end>0x100000000ULL ||
      ((arena.base|arena.end)&4095) || arena.end-arena.base<4096 ||
      Overlap(plan.image.base,plan.image.end-plan.image.base,arena.base,arena.end-arena.base))
    return EFI_ACCESS_DENIED;
  EFI_HOB_HANDOFF_INFO_TABLE *hit=GetHobList();
  if ((UINTN)hit!=arena.base) return EFI_ACCESS_DENIED;
  if (hit->Header.HobType!=EFI_HOB_TYPE_HANDOFF ||
      hit->Header.HobLength!=sizeof *hit || hit->Header.Reserved ||
      hit->Version!=EFI_HOB_HANDOFF_TABLE_VERSION ||
      hit->EfiMemoryBottom!=arena.base || hit->EfiMemoryTop!=arena.end ||
      hit->EfiEndOfHobList<arena.base+sizeof *hit ||
      hit->EfiEndOfHobList>arena.end-sizeof(EFI_HOB_GENERIC_HEADER) ||
      hit->EfiEndOfHobList-arena.base>SIZE_1MB ||
      (hit->EfiEndOfHobList&7) ||
      hit->EfiFreeMemoryBottom!=hit->EfiEndOfHobList+sizeof(EFI_HOB_GENERIC_HEADER) ||
      hit->EfiFreeMemoryTop<hit->EfiFreeMemoryBottom ||
      hit->EfiFreeMemoryTop>arena.end || (hit->EfiFreeMemoryTop&7))
    return EFI_COMPROMISED_DATA;
  /* Mu PrePi pages use PHIT free bounds, not allocation HOB exclusions.
   * A protective FDT HOB is insufficient if free_top was widened into FDT.
   * The tree must also be outside existing HOBs and the whole free window. */
  if (Overlap(fdt_phys,length,arena.base,hit->EfiFreeMemoryTop-arena.base))
    return EFI_ACCESS_DENIED;
  EFI_GUID zero={0};
  BOOLEAN tree_alloc=FALSE,conflict=FALSE;
  unsigned tree_guids=0,exact_resources=0,exact_allocs=0;
  UINT64 image=plan.image.base,bytes=plan.image.end-image;
  for (UINTN at=(UINTN)hit;;) {
    EFI_HOB_GENERIC_HEADER *h=(VOID *)at;
    if (h->Reserved || h->HobLength<sizeof *h || (h->HobLength&7))
      return EFI_COMPROMISED_DATA;
    if (at==hit->EfiEndOfHobList) {
      if (h->HobType!=EFI_HOB_TYPE_END_OF_HOB_LIST || h->HobLength!=sizeof *h)
        return EFI_COMPROMISED_DATA;
      break;
    }
    if (h->HobType==EFI_HOB_TYPE_END_OF_HOB_LIST ||
        h->HobLength>hit->EfiEndOfHobList-at ||
        (h->HobType==EFI_HOB_TYPE_HANDOFF && at!=(UINTN)hit))
      return EFI_COMPROMISED_DATA;
    if (h->HobType==EFI_HOB_TYPE_RESOURCE_DESCRIPTOR) {
      EFI_HOB_RESOURCE_DESCRIPTOR *res=(VOID *)h;
      if (h->HobLength<sizeof *res || !ValidRange(res->PhysicalStart,res->ResourceLength))
        return EFI_COMPROMISED_DATA;
      if (Overlap(image,bytes,res->PhysicalStart,res->ResourceLength)) {
        if (h->HobLength==sizeof *res && CompareGuid(&res->Owner,&zero) && res->PhysicalStart==image && res->ResourceLength==bytes &&
            res->ResourceType==EFI_RESOURCE_MEMORY_RESERVED &&
            res->ResourceAttribute==IMAGE_RESOURCE_ATTRIBUTES) exact_resources++;
        else conflict=TRUE;
      }
    } else if (h->HobType==EFI_HOB_TYPE_MEMORY_ALLOCATION) {
      EFI_HOB_MEMORY_ALLOCATION *alloc=(VOID *)h;
      if (h->HobLength<sizeof *alloc) return EFI_COMPROMISED_DATA;
      UINT64 a=alloc->AllocDescriptor.MemoryBaseAddress,n=alloc->AllocDescriptor.MemoryLength;
      if (!ValidRange(a,n) || alloc->AllocDescriptor.MemoryType>=EfiMaxMemoryType)
        return EFI_COMPROMISED_DATA;
      if (Overlap(image,bytes,a,n)) {
        if (h->HobLength==sizeof *alloc && CompareGuid(&alloc->AllocDescriptor.Name,&zero) && a==image && n==bytes && alloc->AllocDescriptor.MemoryType==EfiReservedMemoryType)
          exact_allocs++;
        else conflict=TRUE;
      }
      if (fdt_phys>=a && fdt_phys<a+n && length<=a+n-fdt_phys &&
          (alloc->AllocDescriptor.MemoryType==EfiBootServicesData ||
           alloc->AllocDescriptor.MemoryType==EfiReservedMemoryType)) tree_alloc=TRUE;
    } else if (h->HobType==EFI_HOB_TYPE_GUID_EXTENSION) {
      EFI_HOB_GUID_TYPE *guid=(VOID *)h;
      if (h->HobLength<sizeof *guid) return EFI_COMPROMISED_DATA;
      if (CompareGuid(&guid->Name,&gFdtHobGuid)) {
        if (GET_GUID_HOB_DATA_SIZE(guid)!=sizeof(UINT64) ||
            CompareMem(GET_GUID_HOB_DATA(guid),&fdt_phys,sizeof fdt_phys))
          return EFI_COMPROMISED_DATA;
        tree_guids++;
      }
    }
    at+=h->HobLength; /* bounded above; terminal header was already validated */
  }
  if (conflict || exact_resources>1 || exact_allocs>1 || exact_resources!=exact_allocs)
    return EFI_ACCESS_DENIED;
  if (tree_guids>1) return EFI_COMPROMISED_DATA;
  if (!tree_alloc || !tree_guids) return EFI_NOT_READY;
  if (exact_resources==1) {
    if(CheckOnly){*out=plan;return EFI_SUCCESS;}
    return EFI_ALREADY_STARTED;
  }
  if(CheckOnly)return EFI_NOT_READY;
  enum { Total=sizeof(EFI_HOB_RESOURCE_DESCRIPTOR)+sizeof(EFI_HOB_MEMORY_ALLOCATION) };
  if (hit->EfiFreeMemoryTop-hit->EfiFreeMemoryBottom<Total) return EFI_OUT_OF_RESOURCES;
  /* One real Mu allocation, then two standard records. No partial pair on
   * capacity refusal. Never extend PHIT or describe new allocatable RAM. */
  UINT8 *block=CreateHob(EFI_HOB_TYPE_RESOURCE_DESCRIPTOR,Total);
  if (!block) return EFI_OUT_OF_RESOURCES;
  ZeroMem(block,Total);
  EFI_HOB_RESOURCE_DESCRIPTOR *res=(VOID *)block;
  res->Header.HobType=EFI_HOB_TYPE_RESOURCE_DESCRIPTOR;res->Header.HobLength=sizeof *res;
  res->ResourceType=EFI_RESOURCE_MEMORY_RESERVED;res->ResourceAttribute=IMAGE_RESOURCE_ATTRIBUTES;
  res->PhysicalStart=image;res->ResourceLength=bytes;
  EFI_HOB_MEMORY_ALLOCATION *alloc=(VOID *)(block+sizeof *res);
  alloc->Header.HobType=EFI_HOB_TYPE_MEMORY_ALLOCATION;alloc->Header.HobLength=sizeof *alloc;
  alloc->AllocDescriptor.MemoryBaseAddress=image;alloc->AllocDescriptor.MemoryLength=bytes;
  alloc->AllocDescriptor.MemoryType=EfiReservedMemoryType;
  *out=plan;return EFI_SUCCESS;
}

/* The read-only path shares every bounded reservation/FDT check but can NEVER
 * synthesize a missing pair or mutate HOB/PHIT. Its Out is filled only on success. */
EFI_STATUS PbamValidateCarrierImageReservation(const VOID *dt,UINTN length,UINT64 fdt_phys,
    const PbamCarrierImageObservation *observed,const Span *live,unsigned count,
    Span arena,PbamCarrierImagePlan *out) {
 return CheckOrReserveCarrierImage(TRUE,dt,length,fdt_phys,observed,live,count,arena,out);
}
EFI_STATUS PbamReserveCarrierImage(const VOID *dt,UINTN length,UINT64 fdt_phys,
    const PbamCarrierImageObservation *observed,const Span *live,unsigned count,
    Span arena,PbamCarrierImagePlan *out) {
 return CheckOrReserveCarrierImage(FALSE,dt,length,fdt_phys,observed,live,count,arena,out);
}
