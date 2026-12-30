/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Explicit DEBUG-only reserved-source FDT bridge. NO reclaim or RAM grant.
 * Single-threaded SEC, stable mapped inputs, no observers until GUID commit.
 * After allocation/MMU mutation any failure is terminal; no rollback or retry.
 * Physical source loading, CPU/AP/DMA lifetime remain independent obligations.
 */
#if !defined(PBAM_CARRIER_SPARSE_ENTRY) || !defined(PBAM_CARRIER_SPARSE_READ) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG sparse-entry profile required
#endif
#include <PiPei.h>
#include <Library/ArmLib.h>
#include <Library/ArmMmuLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/HobLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrePiLib.h>
#include <libfdt.h>
#include "BoardLayout.h"
#include "DebugJournalDescriptor.h"
#include "NativeImageBoundConfig.h"
#include "../Library/MemoryMapLib/NativeImageRun.h"
#include "../Library/MemoryMapLib/CarrierImageHandoff.h"
#include "../Library/MemoryMapLib/CarrierImageHob.h"
#include "../Library/MemoryMapLib/SparseCarrierPayload.h"
STATIC CONST EFI_GUID EntryGuid={0xdaee82e6,0x8090,0x4e72,{0xbf,0xb9,0x78,0xc1,0x3c,0xd4,0xe3,0x59}};
STATIC int ReadLog(void *context,unsigned word,unsigned *value){
 if(!value || word<128 || word>=176)return 0;
 *value=((volatile unsigned *)context)[word];return 1;
}
STATIC UINT64 Probe(UINT64 at,BOOLEAN write){
 UINT64 par;
 if(write){__asm__ volatile("at s1e1w, %0"::"r"(at):"memory");}
 else{__asm__ volatile("at s1e1r, %0"::"r"(at):"memory");}
 __asm__ volatile("isb\n mrs %0, par_el1":"=r"(par)::"memory");return par;
}
STATIC BOOLEAN ReadOnly(UINT64 page){
 UINT64 r=Probe(page,FALSE);
 return !(r&1) && (r&0x0000fffffffff000ULL)==page && (Probe(page,TRUE)&1);
}
STATIC BOOLEAN Property(CONST VOID *dt,int chosen,CONST CHAR8 *key,UINTN *offset,unsigned *width){
 int n;CONST UINT8 *v=fdt_getprop(dt,chosen,key,&n);
 if(!v || (n!=4 && n!=8))return FALSE;
 *offset=(UINTN)v-(UINTN)dt;*width=(unsigned)n;return TRUE;
}
STATIC VOID Store(VOID *p,unsigned n,UINT64 value){
 if(n==4){fdt32_t v=cpu_to_fdt32((UINT32)value);CopyMem(p,&v,4);}
 else{fdt64_t v=cpu_to_fdt64(value);CopyMem(p,&v,8);}
}
__attribute__((noinline)) EFI_STATUS PbamPublishReservedSparseEntry(UINTN Copy,UINTN Original,UINTN Bytes){
 if(ArmReadCurrentEL()!=AARCH64_EL1 || !ArmMmuEnabled() || Bytes>MAX_UINT32)return EFI_NOT_READY;
 volatile unsigned *log=(volatile VOID *)(UINTN)BOARD_LOG;
 const PbamImageBuild expected=PBAM_IMAGE_BUILD_EXPECTED;
 PbamImageBinding binding;unsigned long long slot=0;
 if(!journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&slot) ||
    !PbamBindNativeImageRun(log,Original,(unsigned)Bytes,slot,PBAM_CARRIER_IMAGE_CONSUME_STAGE,&expected,&binding))return EFI_ACCESS_DENIED;
 PbamCarrierImageObservation observation;
 if(!PbamReadCarrierHandoff(&binding,ReadLog,(VOID *)log,&observation))return EFI_ACCESS_DENIED;
 const Span live[]={{SEC_FV_BASE,SEC_TOP},{Original,Original+Bytes},{slot,slot+4096}};
 PbamCarrierImagePlan image;
 EFI_STATUS status=PbamValidateCarrierImageReservation((VOID *)Copy,Bytes,Copy,&observation,live,3,
    (Span){SEC_ARENA_BASE,SEC_TOP},&image);
 if(EFI_ERROR(status))return status;
 /* Validation above bounds the HOB list before any unbounded GUID traversal. */
 if(GetFirstGuidHob(&EntryGuid))return EFI_ALREADY_STARTED;
 Span source={image.image.base+0x2000,image.image.end};
 if(!ReadOnly(source.base))return EFI_ACCESS_DENIED;
 UINT8 metadata[PBAM_PACKED_METADATA_MAX];CopyMem(metadata,(VOID *)(UINTN)source.base,24);
 unsigned count=(unsigned)metadata[20]|((unsigned)metadata[21]<<8)|((unsigned)metadata[22]<<16)|((unsigned)metadata[23]<<24);
 if(!count || count>PBAM_PACKED_MAX_CHUNKS)return EFI_COMPROMISED_DATA;
 UINTN n=24+8*count;CopyMem(metadata+24,(VOID *)(UINTN)(source.base+24),n-24);
 if(CompareMem(metadata,(VOID *)(UINTN)source.base,n))return EFI_COMPROMISED_DATA;
 PbamPackedResidents packed;status=PbamReadPackedResidents(metadata,n,source,&packed);
 if(EFI_ERROR(status))return status;
 if(packed.LogicalBytes!=SIZE_16MB)return EFI_UNSUPPORTED;
 /* Verify every mapped source page against actual metadata, not a cached plan.
  * A malformed/mutating table may not repurpose the unmapped continuous head. */
 for(Phys page=image.image.base;page<image.image.end;page+=EFI_PAGE_SIZE){
  BOOLEAN resident=FALSE;
  for(unsigned i=0;i<packed.Count;i++){
   Span s=packed.Residents[i];
   if(s.base<image.image.base+0x2f4c000 && s.end>image.image.base+0x184000)return EFI_ACCESS_DENIED;
   if(page>=(s.base&~4095ULL) && page<((s.end+4095ULL)&~4095ULL))resident=TRUE;
  }
  if(resident){if(!ReadOnly(page))return EFI_ACCESS_DENIED;}
  else if(!(Probe(page,FALSE)&1))return EFI_ACCESS_DENIED;
 }
 CONST VOID *dt=(VOID *)Copy;
 if(fdt_check_full(dt,Bytes) || fdt_totalsize(dt)!=Bytes)return EFI_COMPROMISED_DATA;
 int chosen=fdt_path_offset(dt,"/chosen");UINTN start,end;unsigned sw,ew;
 if(chosen<0 || !Property(dt,chosen,"linux,initrd-start",&start,&sw) ||
    !Property(dt,chosen,"linux,initrd-end",&end,&ew))return EFI_COMPROMISED_DATA;
 UINTN pages=EFI_SIZE_TO_PAGES(Bytes);UINT64 consumer=(UINTN)AllocatePages(pages);
 if(!consumer)return EFI_OUT_OF_RESOURCES;
 UINTN rounded=EFI_PAGES_TO_SIZE(pages);
 if(consumer<SEC_ARENA_BASE || consumer+rounded>Copy || (consumer&EFI_PAGE_MASK))return EFI_ACCESS_DENIED;
 ZeroMem((VOID *)(UINTN)consumer,rounded);CopyMem((VOID *)(UINTN)consumer,dt,Bytes);
 Store((UINT8 *)(UINTN)consumer+start,sw,source.base);Store((UINT8 *)(UINTN)consumer+end,ew,source.end);
 if(fdt_check_full((VOID *)(UINTN)consumer,Bytes))return EFI_COMPROMISED_DATA;
 status=ArmSetMemoryAttributes(consumer,rounded,EFI_MEMORY_WB|EFI_MEMORY_RO|EFI_MEMORY_XP,0);
 if(EFI_ERROR(status))return status;
 for(UINT64 page=consumer;page<consumer+rounded;page+=4096)if(!ReadOnly(page))return EFI_DEVICE_ERROR;
 /* Standard upstream entry argument GUID only; gFdtHobGuid still resource Dt.
  * Allocation HOB/PrePi bounds already protect consumer; no source HOB change. */
 if(!BuildGuidDataHob(&EntryGuid,&consumer,sizeof consumer))return EFI_OUT_OF_RESOURCES;
 return EFI_SUCCESS;
}
