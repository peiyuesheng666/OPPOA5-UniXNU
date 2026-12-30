/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Default-off diagnostic only: preserve original Image reservation and32MiB
 * SEC, then map one RO/XN Device page without reading it. Not payload/XNU.
 */
#if !defined(PBAM_NATIVE_DWC3_SNAPSHOT) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG DWC3 SEC only
#endif
#define PbamEnableMmu PbamEnableDwc3ObservationMmu
#include "BoardSec.c"
#undef PbamEnableMmu
#include "../Library/MemoryMapLib/Dwc3ObservationMapping.h"
BOOLEAN PbamEnableMmu(UINTN,UINTN);
BOOLEAN PbamEnableDwc3ObservationMmu(UINTN Copy,UINTN Original) {
 if(!PbamEnableMmu(Copy,Original))return FALSE;
 PBAM_DWC3_MAPPING_RESULT result;
 return !EFI_ERROR(PbamMapDwc3ObservationPage((CONST VOID *)Copy,
    SwapBytes32(((CONST UINT32 *)Copy)[1]),SEC_ARENA_BASE,Copy,&result)) &&
    result.pages_created==1 && result.mapping_verified;
}
