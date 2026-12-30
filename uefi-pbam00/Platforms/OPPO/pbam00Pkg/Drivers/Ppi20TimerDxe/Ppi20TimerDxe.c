/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#if !defined(PBAM_NATIVE_PERIODIC_TIMER) || defined(MDEPKG_NDEBUG)
#error Explicit native periodic timer DEBUG profile only
#endif
#include "../../Library/MemoryMapLib/Ppi20TimerNative.h"
EFI_STATUS EFIAPI PbamTimerDxeEntry(EFI_HANDLE image,EFI_SYSTEM_TABLE *st){
 (void)image;return PbamTimerNativeInstall(st);
}
