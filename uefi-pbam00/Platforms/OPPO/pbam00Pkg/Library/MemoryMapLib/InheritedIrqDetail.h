/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "GicStateSnapshot.h"
#define PBAM_IRQ_DETAIL_READS 33u
#define PBAM_IRQ_DETAIL_WORDS 15u
/* Separate sequential read-only observation, NOT interrupt isolation/ownership.
 * Exact baseline enable vector from previous phone inventory:ff,0,0,0,0,400,
 * 100,0,0,2,0. Differences remain data, never silently accepted as this baseline.
 * Active-bank mask and OR cover ALL11 banks; mask=OR=0 iff all sampled zero.
 * Nonzero summaries are not a replacement for locating/handling each source.
 * No native caller is installed by this portable core. Normal RAM arguments
 * must not alias; actual FDT/RO-XN identity mapping/lifetime checked by caller. */
typedef struct {
 uint32_t values[PBAM_IRQ_DETAIL_WORDS];
 unsigned reads_completed,rows_published;
} PbamIrqDetail;
uint64_t PbamIrqDetailAddress(unsigned);
unsigned PbamIrqDetailRowReadCount(unsigned);
int PbamObserveIrqDetail(const PbamGicObservationContext *,
 const PbamGicObservationIo *,PbamIrqDetail *);
