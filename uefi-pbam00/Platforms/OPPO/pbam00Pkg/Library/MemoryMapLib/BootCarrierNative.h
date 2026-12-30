/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "BootCarrierTest.h"
/* Unselected DEBUG SEC adapter, no MMIO or mapping writer. It inspects current
 * EL1 translations/PTEs and reads CNTVCT; no guard arm/pet/reset/timer programming.
 * Caller MUST supply a trustworthy timestamp sampled BEFORE the existing guard
 * enable in the SAME boot/counter regime. No current producer passes this.
 * Deadline is absolute and at most start+27s (before 28s bark); never now+27s.
 * A caller-provided timestamp is not proof of same-boot guard/owner/DMA state.
 * Tables must ALREADY be exclusively owned stable WB identity pages in SEC's
 * arena; Dt/live/context/code/stack remain outside destructive test runs.
 * No AP/secondary-core retirement, source copy, RAM ownership or DMA proof here.
 */
#define PBAM_CARRIER_HZ 19200000ULL
#define PBAM_CARRIER_MAX_SECONDS 27ULL
typedef struct {
 Span Tables;
 UINT64 Started,Deadline,Last,Tcr,Ttbr,Mair;
} PbamCarrierNative;
EFI_STATUS PbamInitCarrierNative(PbamCarrierNative *Context,Span Tables,
 UINT64 BeforeGuard,UINT64 AbsoluteDeadline,PbamCarrierTestOps *Ops);
EFI_STATUS PbamCarrierNativeContinue(VOID *Context);
EFI_STATUS PbamCarrierNativeAccess(VOID *Context,Span Run);
