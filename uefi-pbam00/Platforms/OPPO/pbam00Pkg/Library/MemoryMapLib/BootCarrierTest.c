/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "BootCarrierTest.h"
#include <PiPei.h>
#include <Guid/FdtHob.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/HobLib.h>
#include <libfdt.h>
#define ATTR (EFI_RESOURCE_ATTRIBUTE_PRESENT | EFI_RESOURCE_ATTRIBUTE_INITIALIZED | EFI_RESOURCE_ATTRIBUTE_WRITE_BACK_CACHEABLE)
#define MAX_PARTS (2*PBAM_CARRIER_MAX_RUNS+3)
#define BLOCK_BYTES 0x10000ULL
#define PASSES 5u
typedef struct {Span span; unsigned kind;} Part;
typedef struct {
 PbamCarrierReclaimPlan reclaim;
 Part parts[MAX_PARTS]; unsigned count, targets;
 EFI_HOB_RESOURCE_DESCRIPTOR *resource[MAX_PARTS];
 EFI_HOB_HANDOFF_INFO_TABLE phit;
} TestPlan;
static BOOLEAN valid(Span s){return s.base && s.end>s.base && s.end<=0x100000000ULL;}
static BOOLEAN overlap(Span a,Span b){return a.base<b.end && b.base<a.end;}
static BOOLEAN zero_guid(CONST EFI_GUID *g){EFI_GUID z={0};return !CompareMem(g,&z,sizeof z);}
static BOOLEAN add(TestPlan *p,UINT64 a,UINT64 z,unsigned k){
 if(a==z)return TRUE;
 if(a>z || p->count==MAX_PARTS)return FALSE;
 p->parts[p->count++]=(Part){{a,z},k};return TRUE;
}
/* Independent canonical post-publisher validation, bounded before traversal.
 * A forged historical plan/output is never accepted as authority.
 */
static EFI_STATUS prepare(CONST VOID *dt,UINTN bytes,UINT64 phys,Span image,
 Phys initialized,CONST Span *live,unsigned count,Span arena,Span head,TestPlan *p){
 ZeroMem(p,sizeof *p);
 if(!dt || bytes<40 || bytes>SIZE_2MB || fdt_check_full(dt,bytes) ||
  bytes!=fdt_totalsize(dt) || !phys || (phys&7) || phys>=0x100000000ULL || bytes>0x100000000ULL-phys ||
  !valid(arena) || ((arena.base|arena.end)&EFI_PAGE_MASK) || arena.end-arena.base<EFI_PAGE_SIZE ||
  !valid(image) || image.end>0xffc00000ULL || !valid(head) || ((head.base|head.end)&EFI_PAGE_MASK) ||
  overlap(image,arena) || overlap(image,(Span){phys,phys+bytes}) ||
  !live || !count || count>PBAM_CARRIER_MAX_LIVE)return EFI_INVALID_PARAMETER;
 if(PbamPlanBootCarrierReclaim(image,initialized,live,count,&p->reclaim)!=PBAM_CARRIER_OK)return EFI_INVALID_PARAMETER;
 BOOLEAN fit=FALSE;UINT64 cursor=image.base;
 Span busy[PBAM_CARRIER_MAX_LIVE+3];
 for(unsigned i=0;i<count;i++)busy[i]=live[i];
 busy[count]=arena;busy[count+1]=(Span){0x8f600000ULL,0x90000000ULL};
 busy[count+2]=(Span){0xa0100000ULL,0xbff00000ULL};
 for(unsigned i=0;i<p->reclaim.count;i++){
  Span r=p->reclaim.runs[i];
  if(PbamCheckHandoff(dt,(unsigned)bytes,phys,busy,count+3,r.base,r.end-r.base)!=PBAM_OK)return EFI_ACCESS_DENIED;
  if(!add(p,cursor,r.base,0))return EFI_INVALID_PARAMETER;
  if(head.base>=r.base && head.end<=r.end){
   fit=TRUE;
   if(!add(p,r.base,head.base,1) || !add(p,head.base,head.end,2) || !add(p,head.end,r.end,1))return EFI_INVALID_PARAMETER;
  }else if(!add(p,r.base,r.end,1))return EFI_INVALID_PARAMETER;
  cursor=r.end;
 }
 if(!fit)return EFI_ACCESS_DENIED;
 if(!add(p,cursor,image.end,0))return EFI_INVALID_PARAMETER;
 EFI_HOB_HANDOFF_INFO_TABLE *h=GetHobList();
 if((UINTN)h!=arena.base)return EFI_ACCESS_DENIED;
 if(h->Header.HobType!=EFI_HOB_TYPE_HANDOFF || h->Header.HobLength!=sizeof *h || h->Header.Reserved ||
  h->Version!=EFI_HOB_HANDOFF_TABLE_VERSION || h->EfiMemoryBottom!=arena.base || h->EfiMemoryTop!=arena.end ||
  h->EfiEndOfHobList<arena.base+sizeof *h || h->EfiEndOfHobList>arena.end-8 ||
  h->EfiEndOfHobList-arena.base>SIZE_1MB || (h->EfiEndOfHobList&7) ||
  h->EfiFreeMemoryBottom!=h->EfiEndOfHobList+8 || h->EfiFreeMemoryTop<h->EfiFreeMemoryBottom ||
  h->EfiFreeMemoryTop>arena.end || (h->EfiFreeMemoryTop&7))return EFI_COMPROMISED_DATA;
 if(overlap((Span){phys,phys+bytes},(Span){arena.base,h->EfiFreeMemoryTop}))return EFI_ACCESS_DENIED;
 unsigned resources=0,allocations=0,trees=0;BOOLEAN protected_tree=FALSE;
 for(UINTN at=arena.base;;){
  EFI_HOB_GENERIC_HEADER *g=(VOID *)at;
  if(g->Reserved || g->HobLength<8 || (g->HobLength&7))return EFI_COMPROMISED_DATA;
  if(at==h->EfiEndOfHobList){
   if(g->HobType!=EFI_HOB_TYPE_END_OF_HOB_LIST || g->HobLength!=8)return EFI_COMPROMISED_DATA;
   break;
  }
  if(g->HobType==EFI_HOB_TYPE_END_OF_HOB_LIST || g->HobLength>h->EfiEndOfHobList-at ||
    (g->HobType==EFI_HOB_TYPE_HANDOFF && at!=arena.base))return EFI_COMPROMISED_DATA;
  if(g->HobType==EFI_HOB_TYPE_RESOURCE_DESCRIPTOR){
   EFI_HOB_RESOURCE_DESCRIPTOR *r=(VOID *)g;
   if(g->HobLength<sizeof *r || !r->ResourceLength || r->PhysicalStart+r->ResourceLength<=r->PhysicalStart)return EFI_COMPROMISED_DATA;
   if(overlap(image,(Span){r->PhysicalStart,r->PhysicalStart+r->ResourceLength})){
    if(resources==p->count)return EFI_ACCESS_DENIED;
    Part part=p->parts[resources++];
    if(g->HobLength!=sizeof *r || !zero_guid(&r->Owner) || r->ResourceAttribute!=ATTR ||
     r->PhysicalStart!=part.span.base || r->ResourceLength!=part.span.end-part.span.base ||
     r->ResourceType!=(part.kind==0?EFI_RESOURCE_MEMORY_RESERVED:EFI_RESOURCE_SYSTEM_MEMORY))return EFI_ACCESS_DENIED;
    if(part.kind)p->resource[p->targets++]=r;
   }
  }else if(g->HobType==EFI_HOB_TYPE_MEMORY_ALLOCATION){
   EFI_HOB_MEMORY_ALLOCATION *a=(VOID *)g; if(g->HobLength<sizeof *a)return EFI_COMPROMISED_DATA;
   UINT64 base=a->AllocDescriptor.MemoryBaseAddress,n=a->AllocDescriptor.MemoryLength;
   if(!n || base+n<=base || a->AllocDescriptor.MemoryType>=EfiMaxMemoryType)return EFI_COMPROMISED_DATA;
   if(overlap(image,(Span){base,base+n})){
    while(allocations<p->count && p->parts[allocations].kind==1)allocations++;
    if(allocations==p->count)return EFI_ACCESS_DENIED;
    Part part=p->parts[allocations++];
    if(g->HobLength!=sizeof *a || !zero_guid(&a->AllocDescriptor.Name) || base!=part.span.base || n!=part.span.end-base ||
     a->AllocDescriptor.MemoryType!=(part.kind==0?EfiReservedMemoryType:EfiBootServicesData))return EFI_ACCESS_DENIED;
   }
   if(phys>=base && phys<base+n && bytes<=base+n-phys &&
    (a->AllocDescriptor.MemoryType==EfiReservedMemoryType || a->AllocDescriptor.MemoryType==EfiBootServicesData))protected_tree=TRUE;
  }else if(g->HobType==EFI_HOB_TYPE_GUID_EXTENSION){
   EFI_HOB_GUID_TYPE *a=(VOID *)g;if(g->HobLength<sizeof *a)return EFI_COMPROMISED_DATA;
   if(CompareGuid(&a->Name,&gFdtHobGuid)){
    if(GET_GUID_HOB_DATA_SIZE(a)!=sizeof phys || CompareMem(GET_GUID_HOB_DATA(a),&phys,sizeof phys))return EFI_COMPROMISED_DATA;
    trees++;
   }
  }
  at+=g->HobLength;
 }
 while(allocations<p->count && p->parts[allocations].kind==1)allocations++;
 if(resources!=p->count || allocations!=p->count || !p->targets || trees!=1 || !protected_tree)return EFI_NOT_READY;
 CopyMem(&p->phit,h,sizeof *h);return EFI_SUCCESS;
}
static UINT64 pattern(unsigned pass,UINT64 address){
 switch(pass){
 case 0:return 0x5555555555555555ULL;
 case 1:return 0xaaaaaaaaaaaaaaaaULL;
 case 2:return address ^ 0x6db6db6d92492492ULL;
 case 3:return ~(address ^ 0x6db6db6d92492492ULL);
 default:return 0;
 }
}
static EFI_STATUS ready(CONST TestPlan *p,CONST PbamCarrierTestOps *ops){
 EFI_STATUS status=ops->Continue(ops->Context);if(EFI_ERROR(status))return status;
 for(unsigned i=0;i<p->reclaim.count;i++){
  status=ops->CheckAccess(ops->Context,p->reclaim.runs[i]);if(EFI_ERROR(status))return status;
 }
 return ops->Continue(ops->Context);
}
EFI_STATUS PbamTestBootCarrierHobs(CONST VOID *dt,UINTN bytes,UINT64 phys,Span image,
 Phys initialized,CONST Span *live,unsigned count,Span arena,Span head,
 CONST PbamCarrierTestOps *ops,PbamCarrierTestResult *out){
 if(!out)return EFI_INVALID_PARAMETER;
 ZeroMem(out,sizeof *out);
 if(!ops || !ops->CheckAccess || !ops->Continue)return EFI_INVALID_PARAMETER;
 TestPlan p;EFI_STATUS status=prepare(dt,bytes,phys,image,initialized,live,count,arena,head,&p);
 if(EFI_ERROR(status))return status;
 status=ready(&p,ops);if(EFI_ERROR(status))return status;
 for(unsigned pass=0;pass<PASSES;pass++){
  status=ready(&p,ops);if(EFI_ERROR(status))return status;
  /* Write EVERY run before verifying ANY run. Address-dependent passes detect
   * aliases between different pages/runs, unlike independent per-page loops.
   */
  for(unsigned i=0;i<p.reclaim.count;i++){
   Span r=p.reclaim.runs[i];
   for(UINT64 a=r.base;a<r.end;){
    status=ops->Continue(ops->Context);if(EFI_ERROR(status))return status;
    UINT64 end=r.end-a>BLOCK_BYTES?a+BLOCK_BYTES:r.end;
    for(;a<end;a+=8){*(volatile UINT64 *)(UINTN)a=pattern(pass,a);out->WrittenBytes+=8;}
   }
  }
  MemoryFence();
  for(unsigned i=0;i<p.reclaim.count;i++){
   Span r=p.reclaim.runs[i];
   for(UINT64 a=r.base;a<r.end;){
    status=ops->Continue(ops->Context);if(EFI_ERROR(status))return status;
    UINTN n=(UINTN)(r.end-a>BLOCK_BYTES?BLOCK_BYTES:r.end-a);
    if(WriteBackInvalidateDataCacheRange((VOID *)(UINTN)a,n)!=(VOID *)(UINTN)a)return EFI_DEVICE_ERROR;
    a+=n;
   }
  }
  MemoryFence();status=ready(&p,ops);if(EFI_ERROR(status))return status;
  for(unsigned i=0;i<p.reclaim.count;i++){
   Span r=p.reclaim.runs[i];
   for(UINT64 a=r.base;a<r.end;){
    status=ops->Continue(ops->Context);if(EFI_ERROR(status))return status;
    UINT64 end=r.end-a>BLOCK_BYTES?a+BLOCK_BYTES:r.end;
    for(;a<end;a+=8){
     UINT64 want=pattern(pass,a),got=*(CONST volatile UINT64 *)(UINTN)a;out->VerifiedBytes+=8;
     if(got!=want){out->FaultAddress=a;out->Expected=want;out->Observed=got;return EFI_DEVICE_ERROR;}
    }
   }
  }
  out->CompletedPasses++;
 }
 /* The zero pass was also written back and verified. No fallible operation
  * remains after rechecking exact current HOB/FDT/PHIT and the fixed deadline.
  * Commit is only valid with the documented single-threaded no-observer SEC.
  */
 TestPlan final;status=prepare(dt,bytes,phys,image,initialized,live,count,arena,head,&final);
 if(EFI_ERROR(status))return status;
 if(CompareMem(&p,&final,sizeof p))return EFI_COMPROMISED_DATA;
 status=ready(&p,ops);if(EFI_ERROR(status))return status;
 MemoryFence();
 for(unsigned i=0;i<p.targets;i++)p.resource[i]->ResourceAttribute|=EFI_RESOURCE_ATTRIBUTE_TESTED;
 MemoryFence();
 out->PromotedResources=p.targets;return EFI_SUCCESS;
}
