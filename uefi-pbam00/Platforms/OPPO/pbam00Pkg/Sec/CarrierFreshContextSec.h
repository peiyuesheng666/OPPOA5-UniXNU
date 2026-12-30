/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "../Library/MemoryMapLib/SparseCarrierPayload.h"
#include "../Library/MemoryMapLib/BootCarrierNative.h"
#include "../Library/DebugGuardLib/GuardEpoch.h"
/* Reconstructed INPUT inventory, NOT an ownership or initialized-prefix grant.
 * All Image pages remain reserved; even the proposed Head stays unmapped. */
typedef struct {
 UINT64 Version,Bytes;
 Span Image,Shim,Source,Head,Arena;
 UINT64 OriginalFdt,ResourceFdt,ConsumerFdt,FdtBytes,Slot;
 PbamGuardEpoch Epoch;
 PbamCarrierNative Native;
 PbamPackedResidents Packed;
 Span Retained[PBAM_CARRIER_MAX_LIVE];
 unsigned RetainedCount;
} PbamFreshCarrierContext;
EFI_STATUS PbamBuildFreshCarrierContext(PbamFreshCarrierContext *Context);
__attribute__((noreturn)) VOID PbamContinueCarrierFromFreshStack(VOID);
