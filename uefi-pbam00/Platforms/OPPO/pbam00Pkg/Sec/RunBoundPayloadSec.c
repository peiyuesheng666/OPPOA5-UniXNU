/* Explicit DEBUG native run-bound payload caller. Never selected by default.
 * No synthetic carrier mailbox, extra-RAM resource, XNU invocation or guard
 * modification. Content installation and DMA lifetime need separate review.
 */
#if !defined(PBAM_RUN_BOUND_PAYLOAD) || !defined(PBAM_IMAGE_RESERVE) || defined(MDEPKG_NDEBUG)
#error Explicit guarded native DEBUG payload profile only
#endif
#define PbamReserveBoundNativeImage PbamReserveAndPublishBoundPayload
#define PbamEnableMmu PbamEnableRunBoundPayloadMmu
#include "BoardSec.c"
#undef PbamReserveBoundNativeImage
#undef PbamEnableMmu
#include "NativeImageBoundConfig.h"
#include "DebugJournalDescriptor.h"
#include "../Library/MemoryMapLib/RunBoundPayload.h"
#include "../Library/MemoryMapLib/NativeImagePayloadMmu.h"

BOOLEAN PbamReserveBoundNativeImage(UINTN Copy,UINTN Original,UINTN Bytes);
BOOLEAN PbamEnableMmu(UINTN Copy,UINTN Original);
STATIC PbamImagePayloadPlan mBoundPayload;
STATIC BOOLEAN mPrepared,mMappingAttempted;

BOOLEAN PbamReserveAndPublishBoundPayload(UINTN Copy,UINTN Original,UINTN Bytes) {
  if(mPrepared || mMappingAttempted)return FALSE;
  /* Same original source reservation function as existing native SEC, not a
   * synthetic observer. A later failure leaves this safe parent reservation;
   * it never releases or widens PHIT, and SEC stops before DXE.
   */
  if(!PbamReserveBoundNativeImage(Copy,Original,Bytes))return FALSE;
  CONST volatile unsigned *log=(CONST VOID *)(UINTN)BOARD_LOG;
  unsigned long long slot=0;
  if(!journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&slot))return FALSE;
  CONST PbamImageBuild expected=PBAM_IMAGE_BUILD_EXPECTED;
  CONST Span live[]={{SEC_FV_BASE,SEC_TOP},{BOARD_LOG,BOARD_LOG+EFI_PAGE_SIZE}};
  EFI_STATUS status=PbamPublishRunBoundPayload((VOID *)Copy,Bytes,Copy,Original,
      slot,log,&expected,live,2,(Span){SEC_ARENA_BASE,SEC_TOP},&mBoundPayload);
  if(EFI_ERROR(status))return FALSE;
  mPrepared=TRUE;return TRUE;
}
BOOLEAN PbamEnableRunBoundPayloadMmu(UINTN Copy,UINTN Original) {
  if(!mPrepared || mMappingAttempted || mBoundPayload.payload.fdt_base!=Copy)return FALSE;
  mMappingAttempted=TRUE;
  if(!PbamEnableMmu(Copy,Original))return FALSE;
  /* Existing exact mapper verifies the parent HOB and unmapped guards; only
   * Image FAT pages become WB/RO/XP. Partial MMU failure is terminal, no retry.
   */
  return !EFI_ERROR(PbamMapImagePayload(&mBoundPayload));
}
