#if !defined(PBAM_EXPANDED_CARRIER) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG expanded carrier profile required
#endif
/* EXPERIMENTAL EXPANDED CARRIER PROFILE v2; never selected by default.
 * Separate from fixed stock-size native source; no ownership/copy/DMA proof. */
/* Explicit source reservation consumer before MMU. No source mappings/RAM
 * import and no implication that LK/DMA relinquished the complete Image. */
#include <Uefi.h>
#include "BoardLayout.h"
#include "DebugJournalDescriptor.h"
#include "NativeImageBoundConfig.h"
#include "../Library/MemoryMapLib/NativeImageRun.h"
#include "../Library/MemoryMapLib/CarrierImageHob.h"
#include "../Library/MemoryMapLib/CarrierImageHandoff.h"
#if !defined(PBAM_SEC_PSTORE) || !defined(PBAM_PSTORE_JOURNAL) || !defined(PBAM_RECLAIM_SLOT0)
#error Explicit journal and exact reclaimed slot required
#endif
STATIC int BoundLogRead(void *context,unsigned word,unsigned *value) {
 const volatile unsigned *log=context;
 if(!value || word<PBAM_CARRIER_IMAGE_HANDOFF_WORD ||
    word>=PBAM_CARRIER_IMAGE_HANDOFF_WORD+PBAM_CARRIER_IMAGE_HANDOFF_WORDS)return 0;
 *value=log[word];return 1;
}
__attribute__((noinline)) BOOLEAN PbamReserveBoundCarrierImage(UINTN Copy,UINTN Original,UINTN Bytes) {
 volatile unsigned *log=(volatile VOID *)(UINTN)BOARD_LOG;
 const PbamImageBuild expected=PBAM_IMAGE_BUILD_EXPECTED;
 PbamImageBinding binding;unsigned long long slot=0;
 if(Bytes>MAX_UINT32 || !journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&slot) ||
    !PbamBindNativeImageRun(log,Original,(unsigned)Bytes,slot,PBAM_CARRIER_IMAGE_CONSUME_STAGE,&expected,&binding))return FALSE;
 PbamCarrierImageObservation observation;
 if(!PbamReadCarrierHandoff(&binding,BoundLogRead,(VOID *)log,&observation))return FALSE;
 const Span live[]={{SEC_FV_BASE,SEC_TOP},{Original,Original+Bytes},{slot,slot+4096}};
 PbamCarrierImagePlan reserved;
 return !EFI_ERROR(PbamReserveCarrierImage((VOID *)Copy,Bytes,Copy,&observation,live,3,
     (Span){SEC_ARENA_BASE,SEC_TOP},&reserved));
}
