/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <Uefi.h>
typedef struct {UINTN pages_created;BOOLEAN mapping_verified;} PBAM_USB_WRAPPER_MAPPING_RESULT;
/* Explicit DEBUG: mapping/inspection only. No device access or DMA/RAM grant.
 * Immutable copied FDT and live owned table bounds required; failure is terminal,
 * including partial mapping. No retry, rollback or clock accessibility promise. */
EFI_STATUS PbamMapUsbWrapperObservationPage(CONST VOID *,UINTN,UINTN,UINTN,PBAM_USB_WRAPPER_MAPPING_RESULT *);
BOOLEAN PbamInspectUsbWrapperObservationPage(UINTN,UINTN);
