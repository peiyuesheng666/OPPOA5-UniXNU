/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <Uefi.h>
#include "GicRuntimeBinding.h"
typedef struct {
 PbamGicRuntimeBinding binding;
 UINTN pages_created;
 BOOLEAN mapping_verified;
} PBAM_GIC_MAPPING_RESULT;
/* Experimental native adapter, NOT selected by any INF/default configuration.
 * Caller must establish immutable copied-normal-RAM FDT and independently
 * owned, live page-table RAM bounds inside SEC arena; input/output nonaliasing.
 * One-shot only: initial absence is mandatory, so a partial mapping failure
 * refuses a second call. No cleanup/retry, MMIO read/write, IRQ/timer changes,
 * GCD/RAM advertisement, guard pet/rearm or security ownership claim. */
EFI_STATUS PbamMapGicObservationPages(CONST VOID *,UINTN,UINTN,UINTN,PBAM_GIC_MAPPING_RESULT *);
