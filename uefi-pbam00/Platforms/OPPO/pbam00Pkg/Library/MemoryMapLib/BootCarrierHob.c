#include "BootCarrierHob.h"
#include <PiPei.h>
#include <Guid/FdtHob.h>
#include <Library/BaseMemoryLib.h>
#include <Library/HobLib.h>
#include <Library/PrePiLib.h>
#include <libfdt.h>
#define ATTR (EFI_RESOURCE_ATTRIBUTE_PRESENT | EFI_RESOURCE_ATTRIBUTE_INITIALIZED | EFI_RESOURCE_ATTRIBUTE_WRITE_BACK_CACHEABLE)
#define MAX_PARTS (2*PBAM_CARRIER_MAX_RUNS+3)
typedef struct { Span span; unsigned kind; } Part; /* 0=retain, 1=free, 2=head */
STATIC BOOLEAN Valid(Span s){return s.base && s.end>s.base && s.end<=0x100000000ULL;}
STATIC BOOLEAN Range(UINT64 a,UINT64 n){return n && a+n>a;}
STATIC BOOLEAN Overlap(Span a,Span b){return a.base<b.end && b.base<a.end;}
STATIC BOOLEAN ZeroGuid(CONST EFI_GUID *g){EFI_GUID zero={0};return CompareMem(g,&zero,sizeof zero)==0;}
STATIC BOOLEAN Add(Part *p,unsigned *n,UINT64 a,UINT64 z,unsigned k){
 if(a==z)return TRUE;
 if(a>z || *n>=MAX_PARTS)return FALSE;
 p[(*n)++]=(Part){{a,z},k};return TRUE;
}
EFI_STATUS PbamPublishBootCarrierHobs(CONST VOID *dt,UINTN bytes,UINT64 fdt_phys,
 Span image,Phys initialized,CONST Span *live,unsigned count,Span arena,Span head,
 PbamCarrierHobPlan *out){
 if(!out)return EFI_INVALID_PARAMETER;
 ZeroMem(out,sizeof *out);
 if(!dt || bytes<40 || bytes>SIZE_2MB || bytes>MAX_UINT32 ||
    fdt_check_full(dt,bytes) || bytes!=fdt_totalsize(dt) ||
    !fdt_phys || (fdt_phys&7) || fdt_phys>=0x100000000ULL || bytes>0x100000000ULL-fdt_phys ||
    !Valid(image) || image.base<0x10000000ULL || image.end>0xffc00000ULL ||
    ((image.base|image.end)&EFI_PAGE_MASK) || image.end-image.base>SIZE_512MB ||
    !Valid(arena) || ((arena.base|arena.end)&EFI_PAGE_MASK) || arena.end-arena.base<EFI_PAGE_SIZE ||
    !Valid(head) || ((head.base|head.end)&EFI_PAGE_MASK) ||
    Overlap(image,arena) || Overlap(image,(Span){fdt_phys,fdt_phys+bytes}) ||
    !live || !count || count>PBAM_CARRIER_MAX_LIVE)return EFI_INVALID_PARAMETER;
 PbamCarrierHobPlan plan={0};plan.head=head;
 if(PbamPlanBootCarrierReclaim(image,initialized,live,count,&plan.reclaim)!=PBAM_CARRIER_OK)
  return EFI_INVALID_PARAMETER;
 BOOLEAN fit=FALSE;
 for(unsigned i=0;i<plan.reclaim.count;i++)
  if(head.base>=plan.reclaim.runs[i].base && head.end<=plan.reclaim.runs[i].end)fit=TRUE;
 if(!fit)return EFI_ACCESS_DENIED;
 /* The original FDT and all its exclusions remain authoritative. In particular,
  * never remove a whole initrd envelope merely because packed chunks have gaps.
  */
 Span busy[PBAM_CARRIER_MAX_LIVE+3];
 for(unsigned i=0;i<count;i++)busy[i]=live[i];
 busy[count]=arena;busy[count+1]=(Span){0x8f600000ULL,0x90000000ULL};
 busy[count+2]=(Span){0xa0100000ULL,0xbff00000ULL};
 for(unsigned i=0;i<plan.reclaim.count;i++){
  Span s=plan.reclaim.runs[i];
  if(PbamCheckHandoff(dt,(unsigned)bytes,fdt_phys,busy,count+3,s.base,s.end-s.base)!=PBAM_OK)
   return EFI_ACCESS_DENIED;
 }
 EFI_HOB_HANDOFF_INFO_TABLE *hit=GetHobList();
 if((UINTN)hit!=arena.base)return EFI_ACCESS_DENIED;
 if(hit->Header.HobType!=EFI_HOB_TYPE_HANDOFF || hit->Header.HobLength!=sizeof *hit ||
    hit->Header.Reserved || hit->Version!=EFI_HOB_HANDOFF_TABLE_VERSION ||
    hit->EfiMemoryBottom!=arena.base || hit->EfiMemoryTop!=arena.end ||
    hit->EfiEndOfHobList<arena.base+sizeof *hit ||
    hit->EfiEndOfHobList>arena.end-sizeof(EFI_HOB_GENERIC_HEADER) ||
    hit->EfiEndOfHobList-arena.base>SIZE_1MB || (hit->EfiEndOfHobList&7) ||
    hit->EfiFreeMemoryBottom!=hit->EfiEndOfHobList+sizeof(EFI_HOB_GENERIC_HEADER) ||
    hit->EfiFreeMemoryTop<hit->EfiFreeMemoryBottom || hit->EfiFreeMemoryTop>arena.end ||
    (hit->EfiFreeMemoryTop&7))return EFI_COMPROMISED_DATA;
 if(Overlap((Span){fdt_phys,fdt_phys+bytes},(Span){arena.base,hit->EfiFreeMemoryTop}))return EFI_ACCESS_DENIED;
 EFI_HOB_RESOURCE_DESCRIPTOR *parent_r=NULL;
 EFI_HOB_MEMORY_ALLOCATION *parent_a=NULL;
 unsigned nr=0,na=0,trees=0;BOOLEAN tree_alloc=FALSE,conflict=FALSE;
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
   if(Overlap(image,(Span){r->PhysicalStart,r->PhysicalStart+r->ResourceLength})){
    if(h->HobLength==sizeof *r && r->PhysicalStart==image.base && r->ResourceLength==image.end-image.base &&
       r->ResourceType==EFI_RESOURCE_MEMORY_RESERVED && r->ResourceAttribute==ATTR && ZeroGuid(&r->Owner)){nr++;parent_r=r;}
    else conflict=TRUE;
   }
  }else if(h->HobType==EFI_HOB_TYPE_MEMORY_ALLOCATION){
   EFI_HOB_MEMORY_ALLOCATION *a=(VOID *)h;
   if(h->HobLength<sizeof *a)return EFI_COMPROMISED_DATA;
   UINT64 base=a->AllocDescriptor.MemoryBaseAddress,n=a->AllocDescriptor.MemoryLength;
   if(!Range(base,n) || a->AllocDescriptor.MemoryType>=EfiMaxMemoryType)return EFI_COMPROMISED_DATA;
   if(Overlap(image,(Span){base,base+n})){
    if(h->HobLength==sizeof *a && base==image.base && n==image.end-image.base &&
       a->AllocDescriptor.MemoryType==EfiReservedMemoryType && ZeroGuid(&a->AllocDescriptor.Name)){na++;parent_a=a;}
    else conflict=TRUE;
   }
   if(fdt_phys>=base && fdt_phys<base+n && bytes<=base+n-fdt_phys &&
      (a->AllocDescriptor.MemoryType==EfiReservedMemoryType || a->AllocDescriptor.MemoryType==EfiBootServicesData))tree_alloc=TRUE;
  }else if(h->HobType==EFI_HOB_TYPE_GUID_EXTENSION){
   EFI_HOB_GUID_TYPE *g=(VOID *)h;
   if(h->HobLength<sizeof *g)return EFI_COMPROMISED_DATA;
   if(CompareGuid(&g->Name,&gFdtHobGuid)){
    if(GET_GUID_HOB_DATA_SIZE(g)!=sizeof(UINT64) || CompareMem(GET_GUID_HOB_DATA(g),&fdt_phys,sizeof fdt_phys))return EFI_COMPROMISED_DATA;
    trees++;
   }
  }
  at+=h->HobLength;
 }
 if(conflict || nr>1 || na>1 || nr!=na)return EFI_ACCESS_DENIED;
 if(trees>1)return EFI_COMPROMISED_DATA;
 if(nr!=1 || !tree_alloc || trees!=1)return EFI_NOT_READY;
 Part parts[MAX_PARTS];unsigned np=0;UINT64 cursor=image.base;
 for(unsigned i=0;i<plan.reclaim.count;i++){
  Span s=plan.reclaim.runs[i];
  if(!Add(parts,&np,cursor,s.base,0))return EFI_INVALID_PARAMETER;
  if(head.base>=s.base && head.end<=s.end){
   if(!Add(parts,&np,s.base,head.base,1) || !Add(parts,&np,head.base,head.end,2) || !Add(parts,&np,head.end,s.end,1))return EFI_INVALID_PARAMETER;
  }else if(!Add(parts,&np,s.base,s.end,1))return EFI_INVALID_PARAMETER;
  cursor=s.end;
 }
 if(!Add(parts,&np,cursor,image.end,0))return EFI_INVALID_PARAMETER;
 UINTN total=0;
 for(unsigned i=0;i<np;i++)total+=sizeof(EFI_HOB_RESOURCE_DESCRIPTOR)+(parts[i].kind==1?0:sizeof(EFI_HOB_MEMORY_ALLOCATION));
 if(total>0xfff8 || hit->EfiFreeMemoryTop-hit->EfiFreeMemoryBottom<total)return EFI_OUT_OF_RESOURCES;
 /* One fallible Mu reservation BEFORE touching the parent. Single-threaded SEC
  * has no HOB/GCD observers during this bounded commit. No fallible operation
  * remains; final list contains no overlapping active parent resource/allocation.
  */
 UINT8 *block=CreateHob(EFI_HOB_TYPE_UNUSED,(UINT16)total);
 if(!block)return EFI_OUT_OF_RESOURCES;
 parent_r->Header.HobType=EFI_HOB_TYPE_UNUSED;
 parent_a->Header.HobType=EFI_HOB_TYPE_UNUSED;
 ZeroMem(block,total);
 for(unsigned i=0;i<np;i++){
  Part p=parts[i];UINT64 size=p.span.end-p.span.base;
  EFI_HOB_RESOURCE_DESCRIPTOR *r=(VOID *)block;
  r->Header.HobType=EFI_HOB_TYPE_RESOURCE_DESCRIPTOR;r->Header.HobLength=sizeof *r;
  r->PhysicalStart=p.span.base;r->ResourceLength=size;r->ResourceAttribute=ATTR;
  r->ResourceType=p.kind==0?EFI_RESOURCE_MEMORY_RESERVED:EFI_RESOURCE_SYSTEM_MEMORY;
  block+=sizeof *r;
  if(p.kind!=1){
   EFI_HOB_MEMORY_ALLOCATION *a=(VOID *)block;
   a->Header.HobType=EFI_HOB_TYPE_MEMORY_ALLOCATION;a->Header.HobLength=sizeof *a;
   a->AllocDescriptor.MemoryBaseAddress=p.span.base;a->AllocDescriptor.MemoryLength=size;
   a->AllocDescriptor.MemoryType=p.kind==0?EfiReservedMemoryType:EfiBootServicesData;
   block+=sizeof *a;
  }
 }
 plan.partitions=np;plan.hob_bytes=total;*out=plan;return EFI_SUCCESS;
}
