/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Default-off diagnostic only: preserve original Image reservation and32MiB
 * SEC, then map one RO/XN Device page without reading it. Not payload/XNU.
 */
#if !defined(PBAM_NATIVE_SDCC_LEGACY_SNAPSHOT) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG SDCC_LEGACY SEC only
#endif
#define PbamEnableMmu PbamEnableSdccLegacyObservationMmu
#include "BoardSec.c"
#undef PbamEnableMmu
#include "../Library/MemoryMapLib/SdccLegacyObservationMapping.h"
BOOLEAN PbamEnableMmu(UINTN,UINTN);
BOOLEAN PbamEnableSdccLegacyObservationMmu(UINTN Copy,UINTN Original) {
 if(!PbamEnableMmu(Copy,Original))return FALSE;
 PBAM_SDCC_LEGACY_MAPPING_RESULT result;
 return !EFI_ERROR(PbamMapSdccLegacyObservationPage((CONST VOID *)Copy,
    SwapBytes32(((CONST UINT32 *)Copy)[1]),SEC_ARENA_BASE,Copy,&result)) &&
    result.pages_created==1 && result.mapping_verified;
}
