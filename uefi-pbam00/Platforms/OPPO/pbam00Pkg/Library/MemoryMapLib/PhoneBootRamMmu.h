/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "PhoneBootRam.h"
#include "BootCarrierNative.h"
/* EXPERIMENTAL DEBUG SEC only; currently unselected.
 * Caller ALREADY established the physical handoff/ownership contract in
 * PhoneBootRam.h. This does not establish it. No candidate RAM access or
 * TESTED publication here: only original Mu page-table allocations/writes.
 * Requires an unpublished plan, stable inputs outside the new span and a
 * trustworthy current-boot absolute guard epoch; never pets/rearms it.
 * Failure can leave partial mappings/arena allocations: abandon this boot.
 */
EFI_STATUS PbamMapPhoneBootRamForTest(CONST PbamPhoneBootRamPlan *Plan,
 PbamCarrierNative *Native);
