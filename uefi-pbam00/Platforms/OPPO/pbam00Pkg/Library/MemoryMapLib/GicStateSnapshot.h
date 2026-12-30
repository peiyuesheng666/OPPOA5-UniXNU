/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
/* Bounded NONSECURE-view observation only. Never claims security ownership,
 * effective routing or permission to enable an interrupt.
 * Caller independently validates exact runtime-FDT board/controller binding,
 * MMIO Device/RO/XN identity mapping and MMIO lifetime before supplying I/O.
 * No production/native caller is installed by this portable core. */
#include <stdint.h>
#define PBAM_GICD_BASE 0x0b000000ULL
#define PBAM_GICC_BASE 0x0b002000ULL
#define PBAM_GIC_PAGE_BYTES 0x1000u
#define PBAM_GIC_SNAPSHOT_WORDS 15u
typedef struct {
 uint64_t current_el,daif,cntv_ctl,cntfrq,mpidr;
 /* These are independently verified mapping/binding results, NOT inferred
  * from the constants or from a successful mock read. */
 unsigned runtime_binding_verified,device_ro_xn_identity_verified;
} PbamGicObservationContext;
typedef struct {
 void *context;
 int (*read32)(void *,uint64_t,uint32_t *);
 int (*publish5)(void *,unsigned,const uint32_t [5]);
} PbamGicObservationIo;
typedef struct {
 uint32_t values[PBAM_GIC_SNAPSHOT_WORDS];
 unsigned reads_completed,rows_published;
} PbamGicObservation;
enum { PBAM_GIC_OBS_OK=0,PBAM_GIC_OBS_INVALID=1,PBAM_GIC_OBS_CONTEXT=2,
 PBAM_GIC_OBS_BINDING=3,PBAM_GIC_OBS_READ=4,PBAM_GIC_OBS_PUBLISH=5 };
/* Output/inputs/callback storage must be non-aliasing initialized normal RAM.
 * publish5 copies synchronously. A publication/read failure stops immediately,
 * preserving partial counters/data as diagnostic evidence, never retrying.
 * Snapshot is sequential, NOT atomic: pending/active state may change. */
int PbamObserveGicState(const PbamGicObservationContext *,
 const PbamGicObservationIo *,PbamGicObservation *);
uint64_t PbamGicObservationAddress(unsigned);
