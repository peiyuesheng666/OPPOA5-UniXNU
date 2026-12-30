#pragma once
#include <Uefi.h>
#include "BootCarrierReclaim.h"
/* EXPERIMENTAL, not selected by INF/DSC or any phone caller.
 * SEC single-threaded, BEFORE DXE/GCD import: replace an exact anonymous parent
 * reserved resource/allocation pair with disjoint standard HOBs. Never grow PHIT.
 * Caller ALREADY owns and has independently initialized the stated source
 * prefix, has retired original CPU/stack/code references, and accounts for ALL
 * surviving CPU/DMA references in Live. No bool, FDT hole, planner or HOB grants
 * that ownership. Source need not be CPU mapped; this code never dereferences it.
 * Current FDT reservations/initrd are ALWAYS enforced; a sparse source initrd
 * envelope overlapping the intended head is rejected, not silently exempted.
 * No TESTED attribute is invented: new SYSTEM_MEMORY HOBs stay reserved under
 * the actual Mu GCD classifier until independently tested and explicitly promoted.
 * This is a HOB partition stage, NOT allocatable RAM for XNU yet.
 * No current PC/SP retirement check, cache/MMU/GCD operation, resource release
 * in DXE or loader release hook is implemented here. Head stays allocated as
 * EfiBootServicesData for a separately reviewed future coordinator.
 * Dt, Live, Out and HOB arena must be accessible, stable and non-aliasing. No
 * concurrent HOB consumer/writer is permitted during commit. No retry on failure.
 */
typedef struct {
    PbamCarrierReclaimPlan reclaim;
    Span head;
    unsigned partitions;
    UINTN hob_bytes;
} PbamCarrierHobPlan;
EFI_STATUS PbamPublishBootCarrierHobs(CONST VOID *Dt,UINTN Bytes,UINT64 FdtPhys,
    Span Image,Phys InitializedBytes,CONST Span *Live,unsigned Count,
    Span Arena,Span Head,PbamCarrierHobPlan *Out);
