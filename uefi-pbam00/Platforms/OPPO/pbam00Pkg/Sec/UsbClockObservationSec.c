/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Default-off diagnostic only: preserve original Image reservation and32MiB
 * SEC, then map one RO/XN Device page without reading it. Not payload/XNU.
 */
#if !defined(PBAM_NATIVE_USB_CLOCK_SNAPSHOT) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG USBCLK SEC only
#endif
#define PbamEnableMmu PbamEnableUsbClockObservationMmu
#include "BoardSec.c"
#undef PbamEnableMmu
#include "../Library/MemoryMapLib/UsbClockObservationMapping.h"
BOOLEAN PbamEnableMmu(UINTN,UINTN);
BOOLEAN PbamEnableUsbClockObservationMmu(UINTN Copy,UINTN Original) {
 if(!PbamEnableMmu(Copy,Original))return FALSE;
 PBAM_USBCLK_MAPPING_RESULT result;
 return !EFI_ERROR(PbamMapUsbClockObservationPage((CONST VOID *)Copy,
    SwapBytes32(((CONST UINT32 *)Copy)[1]),SEC_ARENA_BASE,Copy,&result)) &&
    result.pages_created==1 && result.mapping_verified;
}
