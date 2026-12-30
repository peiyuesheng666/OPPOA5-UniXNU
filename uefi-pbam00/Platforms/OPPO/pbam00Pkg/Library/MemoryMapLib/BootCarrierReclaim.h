#pragma once
#include "Handoff.h"
/* Experimental numeric lifetime planner; NOT a memory owner, HOB publisher,
 * allocator, mapping operation or proof that any bootloader loaded this range.
 * Not selected by any INF/DSC. Caller must independently establish the entire
 * copied interval's ownership, initialized bytes, CPU and DMA lifetime, and a
 * COMPLETE stable inventory of every surviving reference (including FAT/root,
 * payload, PC/LR/SP, FDT, runtime allocations). No flags can grant ownership.
 * Never dereferences physical addresses. Inputs and output must not alias.
 */
#define PBAM_CARRIER_MAX_LIVE 64u
#define PBAM_CARRIER_MAX_RUNS (PBAM_CARRIER_MAX_LIVE+1u)
typedef struct {
    Span initialized_pages;
    Span runs[PBAM_CARRIER_MAX_RUNS];
    Phys bytes;
    unsigned count;
} PbamCarrierReclaimPlan;
enum PbamCarrierReclaimResult {
    PBAM_CARRIER_OK, PBAM_CARRIER_ARGUMENT, PBAM_CARRIER_COPY_RANGE,
    PBAM_CARRIER_LIVE_RANGE
};
/* image is the declared container; initialized_bytes is an independently
 * established contiguous prefix, NOT Image.image_size or rounded LK memcpy
 * size. Only complete initialized 4KiB pages may be returned. Each live span
 * retains every page it touches. Overlapping/adjacent live spans are allowed.
 * Refusal clears output. Success may have zero runs and zero bytes.
 */
enum PbamCarrierReclaimResult PbamPlanBootCarrierReclaim(Span image,
    Phys initialized_bytes,const Span *live,unsigned count,
    PbamCarrierReclaimPlan *out);
