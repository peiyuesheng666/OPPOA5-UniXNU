/* QEMU-only fixed ownership contract. NEVER a PBAM00 ownership claim. */
#ifndef PBAM_QEMU_STANDARD_PAYLOAD
#error QEMU payload fixture requires explicit opt-in
#endif
#define PbamEnableMmu PbamModelEnableMmu
#include "../Sec/BoardSec.c"
#undef PbamEnableMmu
#include "../Library/MemoryMapLib/StandardPayloadHob.h"
#include "../Library/MemoryMapLib/StandardPayloadMmu.h"
BOOLEAN PbamEnableMmu(UINTN Copy, UINTN Original);
BOOLEAN PbamModelEnableMmu(UINTN Copy, UINTN Original) {
  Span owner={0x30000000ULL,0x30400000ULL};
  Span live[]={{SEC_FV_BASE,SEC_TOP},{0x10000000ULL,0x10200000ULL}};
  PbamPayloadPlan plan;
  EFI_STATUS status=PbamPublishStandardPayload((VOID *)Copy,
    SwapBytes32(((CONST UINT32 *)Copy)[1]),Copy,owner,live,2,&plan);
  *(volatile UINT64 *)(UINTN)(BOARD_LOG+0x120)=status;
  if(EFI_ERROR(status) || !PbamEnableMmu(Copy,Original))return FALSE;
  status=PbamMapStandardPayload(&plan);
  *(volatile UINT64 *)(UINTN)(BOARD_LOG+0x128)=status;
  return !EFI_ERROR(status);
}
