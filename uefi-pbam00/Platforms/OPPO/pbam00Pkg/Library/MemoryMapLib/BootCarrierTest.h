/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "BootCarrierHob.h"
/* EXPERIMENTAL SEC-only, single core/thread, BEFORE DXE/GCD import. No caller
 * or INF/DSC selects this code. Destructive test of ALL reclaim runs, NOT live
 * carrier pages. Existing head allocation stays BootServicesData throughout.
 *
 * REQUIRED BEFORE CALL: independently established exclusive initialized source
 * ownership, retired PC/LR/SP/stacks, complete stable CPU/DMA live inventory,
 * correct RW/XN Normal-WB identity mapping and cache coherency. Neither HOBs,
 * this test, callbacks nor a passed pattern prove those prerequisites.
 * CheckAccess must independently check every requested run's current mapping;
 * Continue must enforce the existing absolute guard deadline WITHOUT pet/rearm.
 * Both are mandatory, read-only, non-reentrant, and must not mutate inputs,
 * HOBs, live contents or mapping. Context/Dt/Live/Ops/Out and active stack/code
 * must be stable, accessible, nonaliasing and OUTSIDE all reclaim runs.
 * CacheMaintenanceLib implementation must be real and correct on firmware.
 *
 * No allocation, mapping changes, GCD calls, head release, retry or guard pet.
 * On failure RAM can be partially destroyed; HOB promotion is all-or-nothing.
 * Abandon this boot path on failure; do not reuse damaged retired code/data.
 * Passing this bounded pattern set is not exhaustive DRAM/electrical testing.
 */
typedef struct {
 VOID *Context;
 EFI_STATUS (*CheckAccess)(VOID *Context, Span Run);
 EFI_STATUS (*Continue)(VOID *Context);
} PbamCarrierTestOps;
typedef struct {
 UINT64 WrittenBytes, VerifiedBytes, FaultAddress, Expected, Observed;
 unsigned CompletedPasses, PromotedResources;
} PbamCarrierTestResult;
EFI_STATUS PbamTestBootCarrierHobs(CONST VOID *Dt,UINTN Bytes,UINT64 FdtPhys,
 Span Image,Phys InitializedBytes,CONST Span *Live,unsigned Count,
 Span Arena,Span Head,CONST PbamCarrierTestOps *Ops,PbamCarrierTestResult *Out);
