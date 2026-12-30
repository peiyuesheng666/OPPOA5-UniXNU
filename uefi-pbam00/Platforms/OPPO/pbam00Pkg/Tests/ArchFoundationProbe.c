/* Model-only mailbox adapter. Never link this entry into phone firmware. */
#include "ArchFoundationCore.h"
#define MODEL_LOG 0x200e0000ULL
EFI_STATUS EFIAPI ArchFoundationEntry(EFI_HANDLE ImageHandle,EFI_SYSTEM_TABLE *SystemTable){
 (VOID)ImageHandle;(VOID)SystemTable;
 *(volatile UINT64 *)(UINTN)(MODEL_LOG+0x280)=(UINTN)ArchFoundationRun;
 *(volatile UINT64 *)(UINTN)(MODEL_LOG+0x288)=(UINTN)&R;
 return EFI_SUCCESS;
}
