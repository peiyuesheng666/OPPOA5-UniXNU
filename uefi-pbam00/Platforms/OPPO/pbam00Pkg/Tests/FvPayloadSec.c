/* Explicit QEMU experiment only; no phone ownership claim. */
#ifndef PBAM_QEMU_FV_PAYLOAD
#error FV payload fixture requires explicit opt-in
#endif
#define PbamEnableMmu PbamFvModelEnableMmu
#include "../Sec/BoardSec.c"
#undef PbamEnableMmu
#include "FvPayload.h"
#include <Library/ArmMmuLib.h>
#include <Uefi/UefiSpec.h>
BOOLEAN PbamEnableMmu(UINTN Copy, UINTN Original);
STATIC UINT64 At(UINT64 Address,BOOLEAN Write) {
 UINT64 Par;
 if(Write){__asm__ volatile("at s1e1w, %0"::"r"(Address):"memory");}
 else{__asm__ volatile("at s1e1r, %0"::"r"(Address):"memory");}
 __asm__ volatile("isb\n mrs %0, par_el1":"=r"(Par)::"memory");return Par;
}
BOOLEAN PbamFvModelEnableMmu(UINTN Copy,UINTN Original) {
 /* Escaping typed entry addresses preserves their ABI under LTO for the
  * model observer; map symbols alone do not prove a callable signature. */
 *(volatile UINT64 *)(UINTN)(BOARD_LOG+0x150)=(UINTN)PbamFindFvPayload;
 *(volatile UINT64 *)(UINTN)(BOARD_LOG+0x158)=(UINTN)PbamStageFvPayload;
 PBAM_FV_PAYLOAD Plan;
 EFI_STATUS Status=PbamStageFvPayload((VOID *)SEC_FV_BASE,SEC_FV_SIZE,
   (VOID *)Copy,SwapBytes32(((UINT32 *)Copy)[1]),&Plan);
 *(volatile UINT64 *)(UINTN)(BOARD_LOG+0x120)=Status;
 if(EFI_ERROR(Status) || !PbamEnableMmu(Copy,Original))return FALSE;
 *(volatile UINT64 *)(UINTN)(BOARD_LOG+0x130)=Plan.Allocation;
 *(volatile UINT64 *)(UINTN)(BOARD_LOG+0x138)=Plan.ReservedBytes;
 *(volatile UINT64 *)(UINTN)(BOARD_LOG+0x140)=Plan.Source;
 *(volatile UINT64 *)(UINTN)(BOARD_LOG+0x148)=Plan.Bytes;
 for(UINT64 Page=Plan.Allocation;Page<Plan.Allocation+Plan.ReservedBytes;Page+=EFI_PAGE_SIZE) {
   if((At(Page,FALSE)&1) || (At(Page,TRUE)&1))return FALSE;
 }
 Status=ArmSetMemoryAttributes(Plan.Allocation,Plan.ReservedBytes,EFI_MEMORY_WB|EFI_MEMORY_RO|EFI_MEMORY_XP,0);
 *(volatile UINT64 *)(UINTN)(BOARD_LOG+0x128)=Status;
 if(EFI_ERROR(Status))return FALSE;
 for(UINT64 Page=Plan.Allocation;Page<Plan.Allocation+Plan.ReservedBytes;Page+=EFI_PAGE_SIZE) {
  UINT64 Read=At(Page,FALSE),Write=At(Page,TRUE);
  if((Read&1) || (Read&0x0000fffffffff000ULL)!=Page || !(Write&1))return FALSE;
 }
 return TRUE;
}
