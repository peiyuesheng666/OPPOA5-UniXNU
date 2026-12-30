/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "SparseCarrierPayload.h"
#include <PiPei.h>
#include <Guid/FdtHob.h>
#include <Library/BaseMemoryLib.h>
#include <Library/HobLib.h>
#include <Library/PrePiLib.h>
#include <libfdt.h>
#define ATTR (EFI_RESOURCE_ATTRIBUTE_PRESENT | EFI_RESOURCE_ATTRIBUTE_INITIALIZED | EFI_RESOURCE_ATTRIBUTE_WRITE_BACK_CACHEABLE)
STATIC CONST EFI_GUID EntryGuid={0xdaee82e6,0x8090,0x4e72,{0xbf,0xb9,0x78,0xc1,0x3c,0xd4,0xe3,0x59}};
STATIC BOOLEAN Valid(Span s){return s.base && s.end>s.base && s.end<=0x100000000ULL;}
STATIC BOOLEAN Overlap(Span a,Span b){return a.base<b.end && b.base<a.end;}
STATIC BOOLEAN Contains(Span a,Span b){return b.base>=a.base && b.end<=a.end;}
STATIC UINT32 Le32(CONST UINT8 *p){return (UINT32)p[0]|((UINT32)p[1]<<8)|((UINT32)p[2]<<16)|((UINT32)p[3]<<24);}
STATIC UINT64 Le64(CONST UINT8 *p){return (UINT64)Le32(p)|((UINT64)Le32(p+4)<<32);}
EFI_STATUS PbamReadPackedResidents(CONST VOID *metadata,UINTN n,Span source,PbamPackedResidents *out){
 if(!out)return EFI_INVALID_PARAMETER;
 ZeroMem(out,sizeof *out);
 if(!metadata || n<24 || n>PBAM_PACKED_METADATA_MAX || !Valid(source) ||
  (source.base&EFI_PAGE_MASK) || source.end-source.base>SIZE_256MB || n>source.end-source.base)
  return EFI_INVALID_PARAMETER;
 CONST UINT8 *p=metadata;
 if(CompareMem(p,"UNXNFAT1",8))return EFI_COMPROMISED_DATA;
 UINT64 logical=Le64(p+8);UINT32 chunk=Le32(p+16),count=Le32(p+20);
 if(!logical || logical>SIZE_1GB || (logical&511) || chunk!=SIZE_1MB ||
  !count || count>PBAM_PACKED_MAX_CHUNKS || count!=(logical+SIZE_1MB-1)/SIZE_1MB ||
  n!=24u+8u*count)return EFI_COMPROMISED_DATA;
 PbamPackedResidents plan={.Source=source,.LogicalBytes=logical,.Count=count+1};
 plan.Residents[0]=(Span){source.base,source.base+n};
 for(unsigned i=0;i<count;i++){
  UINT64 offset=Le32(p+24+8*i),length=Le32(p+28+8*i);
  if(offset<n || length<8 || offset>source.end-source.base || length>source.end-source.base-offset)
   return EFI_COMPROMISED_DATA;
  Span s={source.base+offset,source.base+offset+length};
  for(unsigned j=0;j<=i;j++)if(Overlap(s,plan.Residents[j]))return EFI_COMPROMISED_DATA;
  plan.Residents[i+1]=s;
 }
 *out=plan;return EFI_SUCCESS;
}
STATIC BOOLEAN Property(VOID *dt,int chosen,CONST CHAR8 *key,VOID **p,unsigned *width,UINT64 *value){
 int n;CONST VOID *v=fdt_getprop(dt,chosen,key,&n);
 if(!v || (n!=4 && n!=8))return FALSE;
 *p=(VOID *)v;*width=(unsigned)n;*value=n==4?fdt32_ld(v):fdt64_ld(v);return TRUE;
}
STATIC VOID Store(VOID *p,unsigned n,UINT64 value){
 if(n==4){fdt32_t v=cpu_to_fdt32((UINT32)value);CopyMem(p,&v,4);}
 else{fdt64_t v=cpu_to_fdt64(value);CopyMem(p,&v,8);}
}
/* Exact still-reserved parent and both protected trees; bounded walk before
 * CreateHob/GetFirstGuidHob. No reads through an attacker-selected HOB pointer.
 */
STATIC EFI_STATUS CheckHobs(Span arena,Span image,Span original,Span consumer){
 EFI_HOB_HANDOFF_INFO_TABLE *h=GetHobList();
 if((UINTN)h!=arena.base)return EFI_ACCESS_DENIED;
 if(h->Header.HobType!=EFI_HOB_TYPE_HANDOFF || h->Header.HobLength!=sizeof *h || h->Header.Reserved ||
  h->Version!=EFI_HOB_HANDOFF_TABLE_VERSION || h->EfiMemoryBottom!=arena.base || h->EfiMemoryTop!=arena.end ||
  h->EfiEndOfHobList<arena.base+sizeof *h || h->EfiEndOfHobList>arena.end-8 ||
  h->EfiEndOfHobList-arena.base>SIZE_1MB || (h->EfiEndOfHobList&7) ||
  h->EfiFreeMemoryBottom!=h->EfiEndOfHobList+8 || h->EfiFreeMemoryTop<h->EfiFreeMemoryBottom ||
  h->EfiFreeMemoryTop>arena.end || (h->EfiFreeMemoryTop&7))return EFI_COMPROMISED_DATA;
 Span free={arena.base,h->EfiFreeMemoryTop};
 if(Overlap(original,free) || Overlap(consumer,free))return EFI_ACCESS_DENIED;
 unsigned nr=0,na=0,trees=0,entries=0;BOOLEAN protected_o=FALSE,protected_c=FALSE,conflict=FALSE;
 EFI_GUID zero={0};
 for(UINTN at=arena.base;;){
  EFI_HOB_GENERIC_HEADER *g=(VOID *)at;
  if(g->Reserved || g->HobLength<8 || (g->HobLength&7))return EFI_COMPROMISED_DATA;
  if(at==h->EfiEndOfHobList){if(g->HobType!=EFI_HOB_TYPE_END_OF_HOB_LIST || g->HobLength!=8)return EFI_COMPROMISED_DATA;break;}
  if(g->HobType==EFI_HOB_TYPE_END_OF_HOB_LIST || g->HobLength>h->EfiEndOfHobList-at ||
   (g->HobType==EFI_HOB_TYPE_HANDOFF && at!=arena.base))return EFI_COMPROMISED_DATA;
  if(g->HobType==EFI_HOB_TYPE_RESOURCE_DESCRIPTOR){
   EFI_HOB_RESOURCE_DESCRIPTOR *r=(VOID *)g;
   if(g->HobLength<sizeof *r || !r->ResourceLength || r->PhysicalStart+r->ResourceLength<=r->PhysicalStart)return EFI_COMPROMISED_DATA;
   Span s={r->PhysicalStart,r->PhysicalStart+r->ResourceLength};
   if(Overlap(s,image)){
    if(g->HobLength==sizeof *r && s.base==image.base && s.end==image.end &&
     r->ResourceType==EFI_RESOURCE_MEMORY_RESERVED && r->ResourceAttribute==ATTR && CompareGuid(&r->Owner,&zero))nr++;
    else conflict=TRUE;
   }
  }else if(g->HobType==EFI_HOB_TYPE_MEMORY_ALLOCATION){
   EFI_HOB_MEMORY_ALLOCATION *a=(VOID *)g;
   if(g->HobLength<sizeof *a || !a->AllocDescriptor.MemoryLength ||
    a->AllocDescriptor.MemoryBaseAddress+a->AllocDescriptor.MemoryLength<=a->AllocDescriptor.MemoryBaseAddress ||
    a->AllocDescriptor.MemoryType>=EfiMaxMemoryType)return EFI_COMPROMISED_DATA;
   Span s={a->AllocDescriptor.MemoryBaseAddress,a->AllocDescriptor.MemoryBaseAddress+a->AllocDescriptor.MemoryLength};
   if(Overlap(s,image)){
    if(g->HobLength==sizeof *a && s.base==image.base && s.end==image.end &&
     a->AllocDescriptor.MemoryType==EfiReservedMemoryType && CompareGuid(&a->AllocDescriptor.Name,&zero))na++;
    else conflict=TRUE;
   }
   if(a->AllocDescriptor.MemoryType==EfiReservedMemoryType || a->AllocDescriptor.MemoryType==EfiBootServicesData){
    if(Contains(s,original))protected_o=TRUE;
    if(Contains(s,consumer))protected_c=TRUE;
   }
  }else if(g->HobType==EFI_HOB_TYPE_GUID_EXTENSION){
   EFI_HOB_GUID_TYPE *a=(VOID *)g;if(g->HobLength<sizeof *a)return EFI_COMPROMISED_DATA;
   if(CompareGuid(&a->Name,&gFdtHobGuid)){
    if(GET_GUID_HOB_DATA_SIZE(a)!=sizeof(UINT64) || CompareMem(GET_GUID_HOB_DATA(a),&original.base,8))return EFI_COMPROMISED_DATA;
    trees++;
   }
   if(CompareGuid(&a->Name,&EntryGuid))entries++;
  }
  at+=g->HobLength;
 }
 if(conflict || nr!=1 || na!=1)return EFI_ACCESS_DENIED;
 if(trees>1 || entries>1)return EFI_COMPROMISED_DATA;
 if(trees!=1 || !protected_o || !protected_c)return EFI_NOT_READY;
 return entries?EFI_ALREADY_STARTED:EFI_SUCCESS;
}
EFI_STATUS PbamPrepareSparsePayload(CONST VOID *dt,UINTN bytes,UINT64 phys,VOID *copy,
 UINT64 copy_phys,CONST VOID *metadata,UINTN metadata_bytes,Span image,Phys initialized,
 Span source,CONST Span *live,unsigned count,Span arena,Span head,PbamSparsePayloadPlan *out){
 if(!out)return EFI_INVALID_PARAMETER;
 ZeroMem(out,sizeof *out);
 if(!dt || !copy || bytes<40 || bytes>SIZE_2MB || !phys || !copy_phys ||
  ((phys|copy_phys)&7) || phys>=0x100000000ULL || copy_phys>=0x100000000ULL ||
  bytes>0x100000000ULL-phys || bytes>0x100000000ULL-copy_phys ||
  (UINTN)dt!=phys || (UINTN)copy!=copy_phys || (UINTN)metadata!=source.base ||
  !Valid(image) || ((image.base|image.end)&EFI_PAGE_MASK) || image.base<0x10000000ULL || image.end>0xffc00000ULL ||
  !Valid(arena) || ((arena.base|arena.end)&EFI_PAGE_MASK) || arena.end-arena.base<EFI_PAGE_SIZE ||
  !Valid(head) || ((head.base|head.end)&EFI_PAGE_MASK) ||
  !initialized || initialized>image.end-image.base || metadata_bytes<24 || metadata_bytes>PBAM_PACKED_METADATA_MAX ||
  !live || !count || count>PBAM_CARRIER_MAX_LIVE-(PBAM_PACKED_MAX_CHUNKS+5) ||
  !Valid(source) || source.base!=image.base+0x2000 || source.end!=image.end ||
  Overlap(image,arena) || Overlap((Span){phys,phys+bytes},(Span){copy_phys,copy_phys+bytes}) ||
  !Contains(arena,(Span){phys,phys+bytes}) || !Contains(arena,(Span){copy_phys,copy_phys+bytes}) ||
  fdt_check_full(dt,bytes) || bytes!=fdt_totalsize(dt) || CompareMem(dt,copy,bytes))return EFI_INVALID_PARAMETER;
 if(source.base+metadata_bytes>image.base+initialized)return EFI_ACCESS_DENIED;
 PbamSparsePayloadPlan p={.ConsumerPhys=copy_phys};
 EFI_STATUS status=PbamReadPackedResidents(metadata,metadata_bytes,source,&p.Packed);
 if(EFI_ERROR(status))return status;
 /* This explicit carrier keeps the existing 16MiB FAT, not a new format. */
 if(p.Packed.LogicalBytes!=SIZE_16MB)return EFI_UNSUPPORTED;
 for(unsigned i=0;i<p.Packed.Count;i++)if(p.Packed.Residents[i].end>image.base+initialized)return EFI_ACCESS_DENIED;
 VOID *start,*end;unsigned sw,ew;UINT64 os,oe;int chosen=fdt_path_offset(copy,"/chosen");
 if(chosen<0 || !Property(copy,chosen,"linux,initrd-start",&start,&sw,&os) ||
  !Property(copy,chosen,"linux,initrd-end",&end,&ew,&oe) || !os || oe<=os || oe>0x100000000ULL)
  return EFI_INVALID_PARAMETER;
 if((sw==4 && source.base>MAX_UINT32) || (ew==4 && source.end>MAX_UINT32))return EFI_BAD_BUFFER_SIZE;
 for(unsigned i=0;i<count;i++)p.Live[p.LiveCount++]=live[i];
 p.Live[p.LiveCount++]=(Span){image.base,source.base};
 for(unsigned i=0;i<p.Packed.Count;i++)p.Live[p.LiveCount++]=p.Packed.Residents[i];
 p.Live[p.LiveCount++]=(Span){phys,phys+bytes};
 p.Live[p.LiveCount++]=(Span){copy_phys,copy_phys+bytes};
 p.Live[p.LiveCount++]=(Span){os,oe};
 if(PbamPlanBootCarrierReclaim(image,initialized,p.Live,p.LiveCount,&p.Reclaim)!=PBAM_CARRIER_OK)return EFI_INVALID_PARAMETER;
 BOOLEAN fit=FALSE;Span busy[PBAM_CARRIER_MAX_LIVE+3];
 for(unsigned i=0;i<p.LiveCount;i++)busy[i]=p.Live[i];
 busy[p.LiveCount]=arena;busy[p.LiveCount+1]=(Span){0x8f600000,0x90000000};busy[p.LiveCount+2]=(Span){0xa0100000,0xbff00000};
 for(unsigned i=0;i<p.Reclaim.count;i++){
  Span r=p.Reclaim.runs[i];
  if(Contains(r,head))fit=TRUE;
  if(PbamCheckHandoff(dt,(unsigned)bytes,phys,busy,p.LiveCount+3,r.base,r.end-r.base)!=PBAM_OK)return EFI_ACCESS_DENIED;
 }
 if(!fit)return EFI_ACCESS_DENIED;
 status=CheckHobs(arena,image,(Span){phys,phys+bytes},(Span){copy_phys,copy_phys+bytes});
 if(EFI_ERROR(status))return status;
 EFI_HOB_HANDOFF_INFO_TABLE *h=GetHobList();
 enum {N=sizeof(EFI_HOB_GUID_TYPE)+sizeof(UINT64)};
 if(h->EfiFreeMemoryTop-h->EfiFreeMemoryBottom<N)return EFI_OUT_OF_RESOURCES;
 EFI_HOB_GUID_TYPE *entry=CreateHob(EFI_HOB_TYPE_GUID_EXTENSION,N);
 if(!entry)return EFI_OUT_OF_RESOURCES;
 /* No fallible operation remains. Only exact two address values differ. */
 Store(start,sw,source.base);Store(end,ew,source.end);
 CopyMem(&entry->Name,&EntryGuid,sizeof EntryGuid);CopyMem(GET_GUID_HOB_DATA(entry),&copy_phys,8);
 *out=p;return EFI_SUCCESS;
}
