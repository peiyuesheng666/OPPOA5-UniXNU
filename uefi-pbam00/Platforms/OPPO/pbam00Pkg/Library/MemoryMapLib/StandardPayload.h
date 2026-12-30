#pragma once
#include "Handoff.h"
/* Local board-side validation, NOT a new consumer protocol or proof of RAM
 * ownership. The loader must establish exclusive ownership of Owned BEFORE
 * calling. Never derive ownership merely from /memory or an Android meminfo.
 * Caller supplies accessible, stable FDT bytes and its actual physical address.
 * Live includes all loader/firmware/DMA buffers, stacks and diagnostics.
 */
typedef struct {
    Phys fdt_base, fdt_bytes;
    Phys initrd_base, initrd_bytes;
    Phys reserved_base, reserved_bytes;
} PbamPayloadPlan;
enum PbamPayloadResult {
    PBAM_PAYLOAD_OK, PBAM_PAYLOAD_ARGUMENT, PBAM_PAYLOAD_FDT,
    PBAM_PAYLOAD_INITRD, PBAM_PAYLOAD_OWNER, PBAM_PAYLOAD_BANKS,
    PBAM_PAYLOAD_RESERVED, PBAM_PAYLOAD_LIVE, PBAM_PAYLOAD_CONFLICT
};
enum PbamPayloadResult PbamPlanStandardPayload(const void *dt, unsigned length,
    Phys fdt_phys, Span owned, const Span *live, unsigned count,
    PbamPayloadPlan *out);
