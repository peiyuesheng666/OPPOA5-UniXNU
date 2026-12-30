#pragma once
#include <PiPei.h>
typedef struct {
  UINT64 Source, Bytes, Allocation, ReservedBytes, Fdt;
} PBAM_FV_PAYLOAD;
/* Caller must already own the bounded FV and the validated PHIT arena.
 * Uses real PrePi reserved-page allocation, not a containing-range exemption
 * for the independent external-payload producer. No MMU operations here. */
EFI_STATUS PbamFindFvPayload(CONST VOID *Fv, UINTN Bytes, CONST VOID **Data, UINTN *Size);
EFI_STATUS PbamStageFvPayload(CONST VOID *Fv, UINTN Bytes, VOID *Copy,
                             UINTN CopyBytes, PBAM_FV_PAYLOAD *Plan);
