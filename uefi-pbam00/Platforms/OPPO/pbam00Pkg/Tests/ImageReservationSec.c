/* EXPLICIT QEMU SEC chain integration, never selected by phone/default INF.
 * Intercepts original SEC's MMU call after its unchanged HOB checks. No source
 * pages are mapped/read here; inherited-source evidence is model-produced.
 */
#ifndef PBAM_QEMU_IMAGE_RESERVATION
#error This is an explicit simulation-only SEC wrapper
#endif
#define PbamEnableMmu PbamImageReservationEnableMmu
#include "../Sec/BoardSec.c"
#undef PbamEnableMmu
#include "ImageReservationFixture.h"
#include "../Library/MemoryMapLib/NativeImageHandoff.h"
#include "../Library/MemoryMapLib/NativeImageHob.h"
BOOLEAN PbamEnableMmu(UINTN Copy,UINTN Original);
STATIC int ModelLogRead(void *context,unsigned word,unsigned *value) {
 const volatile unsigned *log=context;
 if(!value || word<PBAM_IMAGE_HANDOFF_WORD ||
    word>=PBAM_IMAGE_HANDOFF_WORD+PBAM_IMAGE_HANDOFF_WORDS)return 0;
 *value=log[word];return 1;
}
__attribute__((noinline)) BOOLEAN PbamImageReservationEnableMmu(UINTN Copy,UINTN Original) {
 volatile unsigned *log=(volatile VOID *)(UINTN)BOARD_LOG;
 UINTN bytes=SwapBytes32(((CONST UINT32 *)Copy)[1]);
 const unsigned build[4]=PBAM_IMAGE_MODEL_BUILD;
 PbamImageBinding binding={PBAM_IMAGE_MODEL_NONCE,(unsigned)Original,(unsigned)bytes,PBAM_IMAGE_MODEL_SLOT,{0},PBAM_IMAGE_MODEL_SHIM_BYTES};
 for(unsigned i=0;i<4;i++)binding.build[i]=build[i];
 EFI_STATUS status=EFI_COMPROMISED_DATA;
 if(Original!=PBAM_IMAGE_MODEL_DT || log[5]!=0x41354631 ||
    log[6]!=PBAM_IMAGE_MODEL_NONCE || log[7]!=~PBAM_IMAGE_MODEL_NONCE)goto done;
 PbamNativeImageObservation observed;
 if(!PbamReadImageHandoff(&binding,ModelLogRead,(VOID *)log,&observed))goto done;
 const Span live[]={{SEC_FV_BASE,SEC_TOP},{Original,Original+bytes},
   {PBAM_IMAGE_MODEL_SLOT,PBAM_IMAGE_MODEL_SLOT+4096ULL}};
 PbamNativeImagePlan plan;
 status=PbamReserveNativeImage((VOID *)Copy,bytes,Copy,&observed,live,3,
     (Span){SEC_ARENA_BASE,SEC_TOP},&plan);
 if(!EFI_ERROR(status)) {
  log[PBAM_IMAGE_MODEL_STATUS_WORD+2]=(unsigned)plan.image.base;
  log[PBAM_IMAGE_MODEL_STATUS_WORD+3]=(unsigned)(plan.image.end-plan.image.base);
 }
 done:
 log[PBAM_IMAGE_MODEL_STATUS_WORD]=(unsigned)status;
 log[PBAM_IMAGE_MODEL_STATUS_WORD+1]=(unsigned)(status>>32);
 __asm__ volatile("dsb sy" ::: "memory");
 return !EFI_ERROR(status) && PbamEnableMmu(Copy,Original);
}
