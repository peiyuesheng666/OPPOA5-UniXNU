/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <Uefi.h>
typedef struct {UINTN pages_created;BOOLEAN mapping_verified;} PBAM_SDCC_LEGACY_MAPPING_RESULT;
/* Explicit DEBUG: mapping/inspection only. No device access or DMA/RAM grant.
 * Immutable copied FDT and live owned table bounds required; failure is terminal,
 * including partial mapping. No retry, rollback or clock accessibility promise. */
EFI_STATUS PbamMapSdccLegacyObservationPage(CONST VOID *,UINTN,UINTN,UINTN,PBAM_SDCC_LEGACY_MAPPING_RESULT *);
BOOLEAN PbamInspectSdccLegacyObservationPage(UINTN,UINTN);
