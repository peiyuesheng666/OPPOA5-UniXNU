/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <Uefi.h>
typedef struct {
 UINTN low,high,root;unsigned level;UINT64 mair;
 BOOLEAN promoted_attempted,restore_attempted,writable_verified;
} PBAM_ISOLATED_PPI20_MAPPING;
/* Exactly one promote and one cleanup restore of already-verified GIC pages.
 * Caller derives actual owned bounds and first uses original RO binding map.
 * Partial promotion is never retried; one separate cleanup restore is allowed.
 */
EFI_STATUS PbamIsolatedPpi20Mapping(PBAM_ISOLATED_PPI20_MAPPING *,BOOLEAN);
