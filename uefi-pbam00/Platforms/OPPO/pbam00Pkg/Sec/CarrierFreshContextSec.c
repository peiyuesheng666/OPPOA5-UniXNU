/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * DEBUG actual SEC continuation after old-stack retirement. Reconstruct from
 * bounded present HOBs and run-bound log; no old C arguments cross the boundary.
 * DOES NOT prove AP/DMA closure, source ownership or initialized prefix.
 * No Image reads except previously RO-mapped metadata; no Image write, mapping,
 * HOB mutation, TESTED promotion or watchdog/timer programming.
 */
#if !defined(PBAM_CARRIER_FRESH_CONTEXT) || !defined(PBAM_CARRIER_FRESH_DXE_STACK) || !defined(PBAM_CARRIER_SPARSE_ENTRY) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG fresh-stack sparse-context profile required
#endif
#include <PiPei.h>
#include <Guid/FdtHob.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/HobLib.h>
#include <Library/PrePiLib.h>
#include <libfdt.h>
#include "BoardLayout.h"
#include "DebugJournalDescriptor.h"
#include "NativeImageBoundConfig.h"
#include "CarrierFreshContextSec.h"
#include "../Library/MemoryMapLib/NativeImageRun.h"
#include "../Library/MemoryMapLib/CarrierImageHandoff.h"
#include "../Library/MemoryMapLib/CarrierImageHob.h"
STATIC CONST EFI_GUID EntryGuid={0xdaee82e6,0x8090,0x4e72,{0xbf,0xb9,0x78,0xc1,0x3c,0xd4,0xe3,0x59}};
STATIC BOOLEAN Overlap(Span a,Span b){return a.base<b.end && b.base<a.end;}
STATIC Span Pages(Span s){return (Span){s.base&~4095ULL,(s.end+4095ULL)&~4095ULL};}
STATIC UINT64 Probe(UINT64 address,BOOLEAN write){
 UINT64 par;
 if(write){__asm__ volatile("at s1e1w,%0"::"r"(address):"memory");}
 else{__asm__ volatile("at s1e1r,%0"::"r"(address):"memory");}
 __asm__ volatile("isb\n mrs %0,par_el1":"=r"(par)::"memory");return par;
}
STATIC BOOLEAN Mapped(Span s,BOOLEAN ro){
 for(UINT64 a=s.base&~4095ULL;a<s.end;a+=4096){
  UINT64 p=Probe(a,FALSE);
  if((p&1) || (p&0x0000fffffffff000ULL)!=a || (p>>56)!=255)return FALSE;
  if(ro && !(Probe(a,TRUE)&1))return FALSE;
 }
 return TRUE;
}
STATIC int ReadLog(void *context,unsigned word,unsigned *value){
 if(!value || word<PBAM_CARRIER_IMAGE_HANDOFF_WORD || word>=PBAM_CARRIER_IMAGE_HANDOFF_WORD+PBAM_CARRIER_IMAGE_HANDOFF_WORDS)return 0;
 *value=((CONST volatile unsigned *)context)[word];return 1;
}
/* Bound complete HOB list before GUID lookup or FDT pointer dereference.
 * Exact Image reservation is checked independently afterwards. */
STATIC EFI_STATUS Trees(PbamFreshCarrierContext *c){
 EFI_HOB_HANDOFF_INFO_TABLE *h=GetHobList();
 if((UINTN)h!=SEC_ARENA_BASE)return EFI_ACCESS_DENIED;
 if(h->Header.HobType!=EFI_HOB_TYPE_HANDOFF || h->Header.HobLength!=sizeof *h || h->Header.Reserved ||
  h->Version!=EFI_HOB_HANDOFF_TABLE_VERSION || h->EfiMemoryBottom!=SEC_ARENA_BASE || h->EfiMemoryTop!=SEC_TOP ||
  h->EfiEndOfHobList<SEC_ARENA_BASE+sizeof *h || h->EfiEndOfHobList>SEC_ARENA_BASE+SIZE_1MB-8 ||
  (h->EfiEndOfHobList&7) || h->EfiFreeMemoryBottom!=h->EfiEndOfHobList+8 ||
  h->EfiFreeMemoryTop<h->EfiFreeMemoryBottom || h->EfiFreeMemoryTop>SEC_TOP-SEC_STACK_SIZE || (h->EfiFreeMemoryTop&7))return EFI_COMPROMISED_DATA;
 unsigned resource=0,entry=0;
 for(UINTN at=SEC_ARENA_BASE;;){
  EFI_HOB_GENERIC_HEADER *g=(VOID *)at;
  if(g->Reserved || g->HobLength<8 || (g->HobLength&7))return EFI_COMPROMISED_DATA;
  if(at==h->EfiEndOfHobList){if(g->HobType!=EFI_HOB_TYPE_END_OF_HOB_LIST || g->HobLength!=8)return EFI_COMPROMISED_DATA;break;}
  if(g->HobType==EFI_HOB_TYPE_END_OF_HOB_LIST || g->HobLength>h->EfiEndOfHobList-at ||
   (g->HobType==EFI_HOB_TYPE_HANDOFF && at!=SEC_ARENA_BASE))return EFI_COMPROMISED_DATA;
  if(g->HobType==EFI_HOB_TYPE_GUID_EXTENSION){
   EFI_HOB_GUID_TYPE *v=(VOID *)g;if(g->HobLength<sizeof *v)return EFI_COMPROMISED_DATA;
   if(CompareGuid(&v->Name,&gFdtHobGuid) || CompareGuid(&v->Name,&EntryGuid)){
    if(GET_GUID_HOB_DATA_SIZE(v)!=sizeof(UINT64))return EFI_COMPROMISED_DATA;
    UINT64 p;CopyMem(&p,GET_GUID_HOB_DATA(v),sizeof p);
    if((p&4095) || p<h->EfiFreeMemoryTop || p>=SEC_TOP-SEC_STACK_SIZE || c->FdtBytes>SEC_TOP-SEC_STACK_SIZE-p)return EFI_ACCESS_DENIED;
    if(CompareGuid(&v->Name,&gFdtHobGuid)){c->ResourceFdt=p;resource++;}
    else{c->ConsumerFdt=p;entry++;}
   }
  }
  at+=g->HobLength;
 }
 if(resource!=1 || entry!=1 || Overlap(Pages((Span){c->ResourceFdt,c->ResourceFdt+c->FdtBytes}),Pages((Span){c->ConsumerFdt,c->ConsumerFdt+c->FdtBytes})))return EFI_NOT_READY;
 unsigned protected_r=0,protected_c=0;
 for(UINTN at=SEC_ARENA_BASE;at<h->EfiEndOfHobList;){
  EFI_HOB_GENERIC_HEADER *g=(VOID *)at;
  if(g->HobType==EFI_HOB_TYPE_MEMORY_ALLOCATION){
   EFI_HOB_MEMORY_ALLOCATION *a=(VOID *)g;
   if(g->HobLength<sizeof *a)return EFI_COMPROMISED_DATA;
   UINT64 base=a->AllocDescriptor.MemoryBaseAddress,n=a->AllocDescriptor.MemoryLength;
   if(!n || base+n<=base || a->AllocDescriptor.MemoryType>=EfiMaxMemoryType)return EFI_COMPROMISED_DATA;
   if(a->AllocDescriptor.MemoryType==EfiBootServicesData || a->AllocDescriptor.MemoryType==EfiReservedMemoryType){
    if(base<=c->ResourceFdt && c->ResourceFdt<base+n && c->FdtBytes<=base+n-c->ResourceFdt)protected_r++;
    if(base<=c->ConsumerFdt && c->ConsumerFdt<base+n && c->FdtBytes<=base+n-c->ConsumerFdt)protected_c++;
   }
  }
  at+=g->HobLength;
 }
 if(protected_r!=1 || protected_c!=1 || !Mapped((Span){c->ResourceFdt,c->ResourceFdt+c->FdtBytes},FALSE) ||
  !Mapped((Span){c->ConsumerFdt,c->ConsumerFdt+c->FdtBytes},TRUE))return EFI_ACCESS_DENIED;
 return EFI_SUCCESS;
}
STATIC BOOLEAN Keep(PbamFreshCarrierContext *c,Span s){
 if(!s.base || s.end<=s.base || s.end>0x100000000ULL || c->RetainedCount==PBAM_CARRIER_MAX_LIVE || Overlap(Pages(s),c->Head))return FALSE;
 c->Retained[c->RetainedCount++]=s;return TRUE;
}
STATIC BOOLEAN Initrd(CONST VOID *dt,CONST CHAR8 *key,UINT64 *value,UINTN *offset,UINTN *width){
 int n;int chosen=fdt_path_offset(dt,"/chosen");if(chosen<0)return FALSE;
 CONST VOID *p=fdt_getprop(dt,chosen,key,&n);if(!p || (n!=4 && n!=8))return FALSE;
 *value=n==4?fdt32_ld(p):fdt64_ld(p);*offset=(UINTN)p-(UINTN)dt;*width=(UINTN)n;return TRUE;
}
__attribute__((noinline)) EFI_STATUS PbamBuildFreshCarrierContext(PbamFreshCarrierContext *c){
 if(!c)return EFI_INVALID_PARAMETER;
 ZeroMem(c,sizeof *c);c->Version=1;c->Bytes=sizeof *c;
 CONST volatile unsigned *log=(VOID *)(UINTN)BOARD_LOG;
 const PbamImageBuild expected=PBAM_IMAGE_BUILD_EXPECTED;
 PbamImageBinding binding;unsigned long long slot=0;
 c->OriginalFdt=log[18];c->FdtBytes=log[19];
 if(c->FdtBytes<40 || c->FdtBytes>SIZE_2MB || !journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&slot) ||
  !PbamBindNativeImageRun(log,c->OriginalFdt,(unsigned)c->FdtBytes,slot,PBAM_CARRIER_IMAGE_CONSUME_STAGE,&expected,&binding))return EFI_ACCESS_DENIED;
 c->Slot=slot;
 UINT64 now;__asm__ volatile("isb\n mrs %0,cntvct_el0":"=r"(now)::"memory");
 if(!PbamReadGuardEpoch(log,1024,&binding,now,&c->Epoch))return EFI_TIMEOUT;
 PbamCarrierTestOps ops;
 EFI_STATUS s=PbamInitCarrierNative(&c->Native,(Span){SEC_ARENA_BASE,SEC_TOP-SEC_STACK_SIZE},c->Epoch.Before,c->Epoch.Deadline,&ops);
 if(EFI_ERROR(s))return s;
 s=Trees(c);if(EFI_ERROR(s))return s;
 PbamCarrierImageObservation observation;
 if(!PbamReadCarrierHandoff(&binding,ReadLog,(VOID *)log,&observation))return EFI_ACCESS_DENIED;
 CONST Span live[]={{SEC_FV_BASE,SEC_TOP},{c->OriginalFdt,c->OriginalFdt+c->FdtBytes},{slot,slot+4096}};
 PbamCarrierImagePlan image;
 s=PbamValidateCarrierImageReservation((VOID *)(UINTN)c->ResourceFdt,c->FdtBytes,c->ResourceFdt,&observation,live,3,(Span){SEC_ARENA_BASE,SEC_TOP},&image);
 if(EFI_ERROR(s))return s;
 c->Image=image.image;c->Shim=image.shim;c->Source=(Span){image.image.base+0x2000,image.image.end};
 c->Head=(Span){image.image.base+0x184000,image.image.base+0x2f4c000};c->Arena=(Span){SEC_ARENA_BASE,SEC_TOP};
 if(!Mapped((Span){c->Source.base,c->Source.base+4096},TRUE))return EFI_ACCESS_DENIED;
 UINT8 metadata[PBAM_PACKED_METADATA_MAX];CopyMem(metadata,(VOID *)(UINTN)c->Source.base,24);
 unsigned count=(unsigned)metadata[20]|((unsigned)metadata[21]<<8)|((unsigned)metadata[22]<<16)|((unsigned)metadata[23]<<24);
 if(!count || count>PBAM_PACKED_MAX_CHUNKS)return EFI_COMPROMISED_DATA;
 UINTN bytes=24+8*count;CopyMem(metadata+24,(VOID *)(UINTN)(c->Source.base+24),bytes-24);
 if(CompareMem(metadata,(VOID *)(UINTN)c->Source.base,bytes))return EFI_COMPROMISED_DATA;
 s=PbamReadPackedResidents(metadata,bytes,c->Source,&c->Packed);if(EFI_ERROR(s))return s;
 if(c->Packed.LogicalBytes!=SIZE_16MB)return EFI_UNSUPPORTED;
 for(unsigned i=0;i<c->Packed.Count;i++)if(!Keep(c,c->Packed.Residents[i]))return EFI_ACCESS_DENIED;
 if(!Keep(c,(Span){c->Image.base,c->Source.base}) || !Keep(c,(Span){SEC_FV_BASE,SEC_TOP}) ||
  !Keep(c,(Span){c->OriginalFdt,c->OriginalFdt+c->FdtBytes}) || !Keep(c,(Span){slot,slot+4096}) ||
  !Keep(c,(Span){c->ResourceFdt,c->ResourceFdt+c->FdtBytes}) || !Keep(c,(Span){c->ConsumerFdt,c->ConsumerFdt+c->FdtBytes}))return EFI_ACCESS_DENIED;
 CONST VOID *resource=(VOID *)(UINTN)c->ResourceFdt,*consumer=(VOID *)(UINTN)c->ConsumerFdt;
 if(fdt_check_full(consumer,c->FdtBytes) || fdt_totalsize(consumer)!=c->FdtBytes)return EFI_COMPROMISED_DATA;
 UINT64 start,end;UINTN so,eo,sw,ew;
 if(!Initrd(resource,"linux,initrd-start",&start,&so,&sw) || !Initrd(resource,"linux,initrd-end",&end,&eo,&ew) ||
  !Keep(c,(Span){start,end}))return EFI_COMPROMISED_DATA;
 /* Exact two address values may differ, not any other byte; neither tree is edited. */
 for(UINTN i=0;i<c->FdtBytes;i++)if(!(i>=so && i<so+sw) && !(i>=eo && i<eo+ew) &&
  ((CONST UINT8 *)resource)[i]!=((CONST UINT8 *)consumer)[i])return EFI_COMPROMISED_DATA;
 UINT64 cs,ce;UINTN cso,ceo,csw,cew;
 if(!Initrd(consumer,"linux,initrd-start",&cs,&cso,&csw) || !Initrd(consumer,"linux,initrd-end",&ce,&ceo,&cew) ||
  cs!=c->Source.base || ce!=c->Source.end || so!=cso || eo!=ceo || sw!=csw || ew!=cew)return EFI_COMPROMISED_DATA;
 for(UINT64 page=c->Image.base;page<c->Image.end;page+=4096){
  BOOLEAN resident=FALSE;
  for(unsigned i=0;i<c->Packed.Count;i++){
   Span p=Pages(c->Packed.Residents[i]);if(page>=p.base && page<p.end)resident=TRUE;
  }
  if(resident){if(!Mapped((Span){page,page+4096},TRUE))return EFI_ACCESS_DENIED;}
  else if(!(Probe(page,FALSE)&1))return EFI_ACCESS_DENIED;
 }
 /* Geometry only: never call a reclaim planner with a guessed initialized prefix. */
 Span busy[PBAM_CARRIER_MAX_LIVE+2];
 CopyMem(busy,c->Retained,c->RetainedCount*sizeof(Span));
 busy[c->RetainedCount]=(Span){0x8f600000,0x90000000};busy[c->RetainedCount+1]=(Span){0xa0100000,0xbff00000};
 if(PbamCheckHandoff(resource,(unsigned)c->FdtBytes,c->ResourceFdt,busy,c->RetainedCount+2,c->Head.base,c->Head.end-c->Head.base)!=PBAM_OK)return EFI_ACCESS_DENIED;
 return PbamCarrierNativeContinue(&c->Native);
}
__attribute__((noinline,noclone,used,noreturn)) VOID PbamCarrierFreshContextRefuse(EFI_STATUS Status){
 __asm__ volatile(""::"r"(Status):"memory");for(;;)__asm__ volatile("wfe":::"memory");
}
__attribute__((noinline)) EFI_STATUS PbamCarrierFreshContextReady(PbamFreshCarrierContext *Context){
 return PbamCarrierNativeContinue(&Context->Native);
}
__attribute__((noinline,noreturn)) VOID PbamContinueCarrierFromFreshStack(VOID){
 PbamFreshCarrierContext context;
 EFI_STATUS s=PbamBuildFreshCarrierContext(&context);
 if(EFI_ERROR(s))PbamCarrierFreshContextRefuse(s);
 s=PbamCarrierFreshContextReady(&context);
 if(EFI_ERROR(s))PbamCarrierFreshContextRefuse(s);
 LoadDxeCoreFromFv(NULL,0);
 PbamCarrierFreshContextRefuse(EFI_LOAD_ERROR);
}
