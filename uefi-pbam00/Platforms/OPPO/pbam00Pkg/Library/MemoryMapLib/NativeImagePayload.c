#include "NativeImagePayload.h"
#include <PiPei.h>
#include <Guid/FdtHob.h>
#include <Library/BaseMemoryLib.h>
#include <Library/HobLib.h>
#include <Library/PrePiLib.h>
STATIC CONST EFI_GUID EntryArgGuid={
  0xdaee82e6,0x8090,0x4e72,{0xbf,0xb9,0x78,0xc1,0x3c,0xd4,0xe3,0x59}
};
#define IMAGE_ATTRIBUTES (EFI_RESOURCE_ATTRIBUTE_PRESENT | \
  EFI_RESOURCE_ATTRIBUTE_INITIALIZED | EFI_RESOURCE_ATTRIBUTE_WRITE_BACK_CACHEABLE)
STATIC BOOLEAN Range(UINT64 a,UINT64 n) {return n && a+n>a;}
STATIC BOOLEAN Overlap(UINT64 a,UINT64 n,UINT64 b,UINT64 z) {
  return a<b+z && b<a+n; /* both ranges validated first */
}
STATIC BOOLEAN Geometry(CONST PbamImagePayloadPlan *p) {
  if(!p || p->image.base<0x10000000ULL ||
     p->image.end<=p->image.base || p->image.end>0xffc00000ULL ||
     p->image.end-p->image.base!=PBAM_IMAGE_DECLARED_BYTES ||
     ((p->image.base|p->image.end)&EFI_PAGE_MASK) ||
     !p->arena.base || p->arena.end<=p->arena.base ||
     p->arena.end>0x100000000ULL || ((p->arena.base|p->arena.end)&EFI_PAGE_MASK) ||
     p->arena.end-p->arena.base<EFI_PAGE_SIZE ||
     Overlap(p->image.base,PBAM_IMAGE_DECLARED_BYTES,p->arena.base,p->arena.end-p->arena.base))
    return FALSE;
  CONST PbamPayloadPlan *q=&p->payload;
  return q->initrd_base==p->image.base+PBAM_IMAGE_PAYLOAD_RVA &&
    q->initrd_bytes==PBAM_IMAGE_PAYLOAD_BYTES &&
    q->reserved_base==q->initrd_base && q->reserved_bytes==q->initrd_bytes &&
    q->fdt_base && !(q->fdt_base&7) && q->fdt_bytes>=40 && q->fdt_bytes<=SIZE_2MB &&
    q->fdt_base<0x100000000ULL && q->fdt_bytes<=0x100000000ULL-q->fdt_base &&
    !Overlap(q->fdt_base,q->fdt_bytes,p->image.base,PBAM_IMAGE_DECLARED_BYTES);
}
/* Bounded validation precedes any unbounded Mu traversal or CreateHob. */
STATIC EFI_STATUS CheckHobs(CONST PbamImagePayloadPlan *p,BOOLEAN Published) {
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
     hit->EfiFreeMemoryTop<hit->EfiFreeMemoryBottom ||
     hit->EfiFreeMemoryTop>p->arena.end || (hit->EfiFreeMemoryTop&7))return EFI_COMPROMISED_DATA;
  if(Overlap(p->payload.fdt_base,p->payload.fdt_bytes,p->arena.base,
             hit->EfiFreeMemoryTop-p->arena.base))return EFI_ACCESS_DENIED;
  unsigned resources=0,allocations=0,trees=0,entries=0;
  BOOLEAN protected_tree=FALSE,conflict=FALSE;
  for(UINTN at=(UINTN)hit;;) {
    EFI_HOB_GENERIC_HEADER *h=(VOID *)at;
    if(h->Reserved || h->HobLength<sizeof *h || (h->HobLength&7))return EFI_COMPROMISED_DATA;
    if(at==hit->EfiEndOfHobList) {
      if(h->HobType!=EFI_HOB_TYPE_END_OF_HOB_LIST || h->HobLength!=sizeof *h)
        return EFI_COMPROMISED_DATA;
      break;
    }
    if(h->HobType==EFI_HOB_TYPE_END_OF_HOB_LIST ||
       h->HobLength>hit->EfiEndOfHobList-at ||
       (h->HobType==EFI_HOB_TYPE_HANDOFF && at!=(UINTN)hit))return EFI_COMPROMISED_DATA;
    if(h->HobType==EFI_HOB_TYPE_RESOURCE_DESCRIPTOR) {
      EFI_HOB_RESOURCE_DESCRIPTOR *r=(VOID *)h;
      if(h->HobLength<sizeof *r || !Range(r->PhysicalStart,r->ResourceLength))return EFI_COMPROMISED_DATA;
      if(Overlap(r->PhysicalStart,r->ResourceLength,p->image.base,PBAM_IMAGE_DECLARED_BYTES)) {
        if(r->PhysicalStart==p->image.base && r->ResourceLength==PBAM_IMAGE_DECLARED_BYTES &&
           r->ResourceType==EFI_RESOURCE_MEMORY_RESERVED && r->ResourceAttribute==IMAGE_ATTRIBUTES)resources++;
        else conflict=TRUE;
      }
    } else if(h->HobType==EFI_HOB_TYPE_MEMORY_ALLOCATION) {
      EFI_HOB_MEMORY_ALLOCATION *a=(VOID *)h;
      if(h->HobLength<sizeof *a || !Range(a->AllocDescriptor.MemoryBaseAddress,a->AllocDescriptor.MemoryLength) ||
         a->AllocDescriptor.MemoryType>=EfiMaxMemoryType)return EFI_COMPROMISED_DATA;
      UINT64 base=a->AllocDescriptor.MemoryBaseAddress,size=a->AllocDescriptor.MemoryLength;
      if(Overlap(base,size,p->image.base,PBAM_IMAGE_DECLARED_BYTES)) {
        if(base==p->image.base && size==PBAM_IMAGE_DECLARED_BYTES &&
           a->AllocDescriptor.MemoryType==EfiReservedMemoryType)allocations++;
        else conflict=TRUE;
      }
      if(p->payload.fdt_base>=base && p->payload.fdt_base<base+size &&
         p->payload.fdt_bytes<=base+size-p->payload.fdt_base &&
         (a->AllocDescriptor.MemoryType==EfiBootServicesData ||
          a->AllocDescriptor.MemoryType==EfiReservedMemoryType))protected_tree=TRUE;
    } else if(h->HobType==EFI_HOB_TYPE_GUID_EXTENSION) {
      EFI_HOB_GUID_TYPE *g=(VOID *)h;
      if(h->HobLength<sizeof *g)return EFI_COMPROMISED_DATA;
      if(CompareGuid(&g->Name,&gFdtHobGuid) || CompareGuid(&g->Name,&EntryArgGuid)) {
        if(GET_GUID_HOB_DATA_SIZE(g)!=sizeof(UINT64) ||
           CompareMem(GET_GUID_HOB_DATA(g),&p->payload.fdt_base,sizeof(UINT64)))return EFI_COMPROMISED_DATA;
        if(CompareGuid(&g->Name,&gFdtHobGuid))trees++;else entries++;
      }
    }
    at+=h->HobLength;
  }
  if(conflict || resources!=1 || allocations!=1)return EFI_ACCESS_DENIED;
  if(trees>1 || entries>1)return EFI_COMPROMISED_DATA;
  if(!protected_tree || trees!=1)return EFI_NOT_READY;
  if(Published)return entries==1?EFI_SUCCESS:EFI_NOT_READY;
  return entries?EFI_ALREADY_STARTED:EFI_SUCCESS;
}
EFI_STATUS PbamValidateImagePayloadHobs(CONST PbamImagePayloadPlan *p) {return CheckHobs(p,TRUE);}
EFI_STATUS PbamPublishImagePayload(CONST VOID *dt,UINTN length,UINT64 fdt_phys,
    Span image,CONST Span *live,unsigned count,Span arena,PbamImagePayloadPlan *out) {
  if(!out)return EFI_INVALID_PARAMETER;
  ZeroMem(out,sizeof *out);
  if(length>MAX_UINT32 || !live || !count || count>62 || image.base<0x10000000ULL ||
     image.end<=image.base || image.end>0xffc00000ULL ||
     image.end-image.base!=PBAM_IMAGE_DECLARED_BYTES || ((image.base|image.end)&EFI_PAGE_MASK))
    return EFI_INVALID_PARAMETER;
  Span owned={image.base+PBAM_IMAGE_PAYLOAD_RVA,image.base+PBAM_IMAGE_PAYLOAD_RVA+PBAM_IMAGE_PAYLOAD_BYTES};
  Span busy[64];
  for(unsigned i=0;i<count;i++)busy[i]=live[i];
  busy[count]=(Span){image.base,owned.base};busy[count+1]=(Span){owned.end,image.end};
  PbamImagePayloadPlan plan={.image=image,.arena=arena};
  if(PbamPlanStandardPayload(dt,(unsigned)length,fdt_phys,owned,busy,count+2,&plan.payload)!=PBAM_PAYLOAD_OK ||
     !Geometry(&plan))return EFI_INVALID_PARAMETER;
  EFI_STATUS status=CheckHobs(&plan,FALSE);
  if(EFI_ERROR(status))return status;
  EFI_HOB_HANDOFF_INFO_TABLE *hit=GetHobList();
  enum {Bytes=sizeof(EFI_HOB_GUID_TYPE)+sizeof(UINT64)};
  if(hit->EfiFreeMemoryTop-hit->EfiFreeMemoryBottom<Bytes)return EFI_OUT_OF_RESOURCES;
  EFI_HOB_GUID_TYPE *entry=CreateHob(EFI_HOB_TYPE_GUID_EXTENSION,Bytes);
  if(!entry)return EFI_OUT_OF_RESOURCES;
  CopyMem(&entry->Name,&EntryArgGuid,sizeof EntryArgGuid);
  CopyMem(GET_GUID_HOB_DATA(entry),&fdt_phys,sizeof fdt_phys);
  *out=plan;return EFI_SUCCESS;
}
