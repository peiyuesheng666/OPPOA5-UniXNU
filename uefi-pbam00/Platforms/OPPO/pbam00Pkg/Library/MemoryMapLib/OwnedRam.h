#pragma once
#include <Uefi.h>
#include "Handoff.h"
/* Independent RAM resource; does NOT grow PHIT or its PrePi free window.
 * Caller must already own the complete initialized/tested span exclusively,
 * including DMA lifetime. /memory, iomem, holes and successful planning are NOT
 * an ownership grant. All earlier firmware allocations belong in Live.
 * Model callers may satisfy this by synthetic QEMU loader ownership only.
 * No phone caller exists. Inputs/arena are mapped, stable and non-aliasing.
 */
typedef struct {Span owned,arena;UINT64 fdt_base,fdt_bytes;} PbamOwnedRamPlan;
EFI_STATUS PbamPublishOwnedRam(CONST VOID *Dt,UINTN Bytes,UINT64 FdtPhys,
    Span Owned,CONST Span *Live,unsigned Count,Span Arena,PbamOwnedRamPlan *Out);
/* SEC-only: exact single system resource, no allocations in the added span. */
EFI_STATUS PbamValidateOwnedRamHobs(CONST PbamOwnedRamPlan *Plan);

/* Read-only HOB conflict/capacity precursor. Does NOT attest ownership, map
 * memory, read candidate RAM or set INITIALIZED/TESTED. Used before testing
 * a new independent resource; EFI_ALREADY_STARTED is a refusal to retest. */
EFI_STATUS PbamInspectUnpublishedRamHobs(CONST PbamOwnedRamPlan *Plan);
