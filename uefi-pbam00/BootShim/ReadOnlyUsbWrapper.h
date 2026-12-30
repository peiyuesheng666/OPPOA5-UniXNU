/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
/* Observation component only: NO native MMIO accessor, firmware caller, writes,
 * polls, reset/clock control, DMA drain proof or RAM grant. Register provenance:
 * docs/CARRIER_PHONE_DMA.md (A35 DBM contract, 2026-12-26).
 * A future caller must independently establish powered/accessibly mapped MMIO
 * and an already-armed guard. A callback cannot catch bus faults/stalls.
 */
#include "ReadOnlyDwc3.h"
typedef int (*PbamUsbWrapperContinue)(void *);
typedef struct {
    unsigned general_cfg[2];
    unsigned reads; /* attempted read callbacks, including a failed attempt */
    unsigned read_mask; /* bits 0..1: successful callbacks */
    unsigned flags;
} PbamUsbWrapperSample;
#define PBAM_USB_WRAPPER_COMPLETE 1u
#define PBAM_USB_WRAPPER_STABLE 2u
#define PBAM_USB_WRAPPER_BYPASS_OBSERVED 4u
#define PBAM_USB_WRAPPER_GENERAL_CFG 0x070f8808ULL
#define PBAM_USB_WRAPPER_DBM_ENABLE 2u
enum {
    PBAM_USB_WRAPPER_OK = 1,
    PBAM_USB_WRAPPER_BAD_ARGUMENT = -1,
    PBAM_USB_WRAPPER_BAD_FDT = -2,
    PBAM_USB_WRAPPER_READ_FAILED = -3,
    PBAM_USB_WRAPPER_ONES_VALUE = -4,
    PBAM_USB_WRAPPER_UNSTABLE = -5,
    PBAM_USB_WRAPPER_DEADLINE = -6
};
static int PbamUsbWrapperObserve(const void *dt, unsigned bytes,
    PbamDwc3Read32 read32, PbamUsbWrapperContinue next, void *context,
    PbamUsbWrapperSample *sample) {
    if (!sample) return PBAM_USB_WRAPPER_BAD_ARGUMENT;
    memset(sample, 0, sizeof(*sample));
    if (!read32 || !next) return PBAM_USB_WRAPPER_BAD_ARGUMENT;
    /* Existing exact board, compatible, parent, ranges, named wrapper resource
     * and child checks. QSCRATCH lies inside core_base, NOT dwc3 child extent.
     * No USB, DBM or BAM registers are touched to perform this selection.
     */
    if (!PbamDwc3Select(dt, bytes)) return PBAM_USB_WRAPPER_BAD_FDT;
    for (unsigned i=0; i<2; ++i) {
        if (next(context) != 1) return PBAM_USB_WRAPPER_DEADLINE;
        unsigned value=0;
        sample->reads++;
        if (read32(context, PBAM_USB_WRAPPER_GENERAL_CFG, &value) != 1)
            return PBAM_USB_WRAPPER_READ_FAILED;
        sample->general_cfg[i]=value;
        sample->read_mask |= 1u << i;
        if (next(context) != 1) return PBAM_USB_WRAPPER_DEADLINE;
        if (value == 0xffffffffu) return PBAM_USB_WRAPPER_ONES_VALUE;
    }
    sample->flags=PBAM_USB_WRAPPER_COMPLETE;
    /* Conservatively require full register equality; don't interpret other
     * fields, reserved bits, BAM pipes or pending/outstanding transactions.
     */
    if (sample->general_cfg[0] != sample->general_cfg[1])
        return PBAM_USB_WRAPPER_UNSTABLE;
    sample->flags |= PBAM_USB_WRAPPER_STABLE;
    if (!(sample->general_cfg[0] & PBAM_USB_WRAPPER_DBM_ENABLE))
        sample->flags |= PBAM_USB_WRAPPER_BYPASS_OBSERVED;
    return PBAM_USB_WRAPPER_OK;
}
