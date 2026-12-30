/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Opt-in DEBUG resident reader, NOT source retirement or a memory owner.
 * Keeps the complete Image reservation; no TESTED, free RAM, entry GUID,
 * watchdog change or new consumer ABI. All failures are terminal: a mapping
 * operation may already have committed. No retry or claimed rollback.
 * Caller: single CPU, before DXE, stable packet/HOB/FDT/source bytes; inherited
 * CPU/DMA writers and physical loading remain separate unproven obligations.
 */
#if !defined(PBAM_CARRIER_SPARSE_READ) || !defined(PBAM_EXPANDED_CARRIER) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG expanded sparse resident profile required
#endif
#include <PiPei.h>
#include <Library/ArmLib.h>
#include <Library/ArmMmuLib.h>
#include <Library/BaseMemoryLib.h>
#include "BoardLayout.h"
#include "DebugJournalDescriptor.h"
#include "NativeImageBoundConfig.h"
#include "../Library/MemoryMapLib/NativeImageRun.h"
#include "../Library/MemoryMapLib/CarrierImageHandoff.h"
#include "../Library/MemoryMapLib/CarrierImageHob.h"
#include "../Library/MemoryMapLib/SparseCarrierPayload.h"
STATIC int SparseLogRead(void *context,unsigned word,unsigned *value) {
 if(!value || word<PBAM_CARRIER_IMAGE_HANDOFF_WORD ||
    word>=PBAM_CARRIER_IMAGE_HANDOFF_WORD+PBAM_CARRIER_IMAGE_HANDOFF_WORDS)return 0;
 *value=((volatile unsigned *)context)[word];return 1;
}
STATIC UINT64 Probe(UINT64 at,BOOLEAN write) {
 UINT64 par;
 if(write){__asm__ volatile("at s1e1w, %0"::"r"(at):"memory");}
 else{__asm__ volatile("at s1e1r, %0"::"r"(at):"memory");}
 __asm__ volatile("isb\n mrs %0, par_el1":"=r"(par)::"memory");return par;
}
STATIC BOOLEAN Overlap(Span a,Span b){return a.base<b.end && b.base<a.end;}
STATIC Span Pages(Span s){return (Span){s.base&~(Phys)EFI_PAGE_MASK,(s.end+EFI_PAGE_MASK)&~(Phys)EFI_PAGE_MASK};}
STATIC EFI_STATUS Map(Span s) {
 EFI_STATUS status=ArmSetMemoryAttributes(s.base,s.end-s.base,EFI_MEMORY_WB|EFI_MEMORY_RO|EFI_MEMORY_XP,0);
 if(EFI_ERROR(status))return status;
 for(Phys a=s.base;a<s.end;a+=EFI_PAGE_SIZE){
  UINT64 r=Probe(a,FALSE);
  if((r&1) || (r&0x0000fffffffff000ULL)!=a || !(Probe(a,TRUE)&1))return EFI_DEVICE_ERROR;
 }
 return EFI_SUCCESS;
}
__attribute__((noinline)) EFI_STATUS PbamMapBoundCarrierResidents(UINTN Copy,UINTN Original,UINTN Bytes) {
 if(ArmReadCurrentEL()!=AARCH64_EL1 || !ArmMmuEnabled() || Bytes>MAX_UINT32)return EFI_NOT_READY;
 volatile unsigned *log=(volatile VOID *)(UINTN)BOARD_LOG;
 const PbamImageBuild expected=PBAM_IMAGE_BUILD_EXPECTED;
 PbamImageBinding binding;unsigned long long slot=0;
 if(!journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&slot) ||
    !PbamBindNativeImageRun(log,Original,(unsigned)Bytes,slot,PBAM_CARRIER_IMAGE_CONSUME_STAGE,&expected,&binding))return EFI_ACCESS_DENIED;
 PbamCarrierImageObservation observation;
 if(!PbamReadCarrierHandoff(&binding,SparseLogRead,(VOID *)log,&observation))return EFI_ACCESS_DENIED;
 const Span live[]={{SEC_FV_BASE,SEC_TOP},{Original,Original+Bytes},{slot,slot+4096}};
 PbamCarrierImagePlan image;
 /* This must find the exact existing anonymous RESERVED pair. Do not create
  * a replacement if earlier SEC reservation was lost or corrupted. */
 EFI_STATUS status=PbamValidateCarrierImageReservation((VOID *)Copy,Bytes,Copy,&observation,live,3,
     (Span){SEC_ARENA_BASE,SEC_TOP},&image);
 if(EFI_ERROR(status))return status;
 for(Phys a=image.image.base;a<image.image.end;a+=EFI_PAGE_SIZE)
  if(!(Probe(a,FALSE)&1))return EFI_ACCESS_DENIED;
 /* Only the metadata page becomes readable before any table dereference. */
 Span source={image.image.base+0x2000,image.image.end};
 Span metadata_page={source.base,source.base+EFI_PAGE_SIZE};
 status=Map(metadata_page);if(EFI_ERROR(status))return status;
 UINT8 metadata[PBAM_PACKED_METADATA_MAX];
 CopyMem(metadata,(VOID *)(UINTN)source.base,24);
 unsigned count=(unsigned)metadata[20]|((unsigned)metadata[21]<<8)|
    ((unsigned)metadata[22]<<16)|((unsigned)metadata[23]<<24);
 if(!count || count>PBAM_PACKED_MAX_CHUNKS)return EFI_COMPROMISED_DATA;
 UINTN metadata_bytes=24+8*count;
 CopyMem(metadata+24,(VOID *)(UINTN)(source.base+24),metadata_bytes-24);
 if(CompareMem(metadata,(VOID *)(UINTN)source.base,metadata_bytes))return EFI_COMPROMISED_DATA;
 PbamPackedResidents packed;
 status=PbamReadPackedResidents(metadata,metadata_bytes,source,&packed);
 if(EFI_ERROR(status))return status;
 if(packed.LogicalBytes!=SIZE_16MB)return EFI_UNSUPPORTED;
 /* Retain the existing uninterrupted head as an UNMAPPED reservation, not
  * free RAM. Enforce page-rounded exclusion (includes startup and Shim). */
 Span head={image.image.base+0x184000,image.image.base+0x2f4c000};
 Span runs[PBAM_PACKED_MAX_CHUNKS+1];unsigned used=0;
 for(unsigned i=0;i<packed.Count;i++){
  Span s=Pages(packed.Residents[i]);
  if(s.base<source.base || s.end>source.end || Overlap(s,head) || Overlap(s,Pages(image.shim)))
   return EFI_ACCESS_DENIED;
  unsigned at=used;
  while(at && runs[at-1].base>s.base){runs[at]=runs[at-1];at--;}
  runs[at]=s;used++;
 }
 unsigned merged=0;
 for(unsigned i=0;i<used;i++){
  if(merged && runs[i].base<=runs[merged-1].end){
   if(runs[i].end>runs[merged-1].end)runs[merged-1].end=runs[i].end;
  }else runs[merged++]=runs[i];
 }
 for(unsigned i=0;i<merged;i++){
  status=Map(runs[i]);if(EFI_ERROR(status))return status;
 }
 /* Verify every Image page, including all holes; do not read chunk contents.
  * RO is checked with AT write probes; XP also needs independent table audit. */
 for(Phys a=image.image.base;a<image.image.end;a+=EFI_PAGE_SIZE){
  BOOLEAN mapped=FALSE;
  for(unsigned i=0;i<merged;i++)if(a>=runs[i].base && a<runs[i].end)mapped=TRUE;
  UINT64 r=Probe(a,FALSE);
  if(mapped){if((r&1) || (r&0x0000fffffffff000ULL)!=a || !(Probe(a,TRUE)&1))return EFI_DEVICE_ERROR;}
  else if(!(r&1))return EFI_DEVICE_ERROR;
 }
 return EFI_SUCCESS;
}
