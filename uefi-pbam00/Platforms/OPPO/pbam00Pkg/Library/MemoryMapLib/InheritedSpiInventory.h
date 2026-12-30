/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "GicStateSnapshot.h"
/* Separate semantics from historical GicStateSnapshot. Exact order:
 * enables0..10, pending5, active5, priority word168..171, targets168..171.
 * The last two words contain INTID170 in byte lane2; KEEP adjacent raw lanes.
 * This is NOT a full active/pending inventory, ownership or DMA proof.
 * Caller must establish same actual FDT/MMIO lifetime/mapping/CPU binding as
 * the original GIC observer. Non-aliasing initialized normal-RAM arguments.
 * No native caller, journal tags or production profile is installed here. */
#define PBAM_SPI_INVENTORY_WORDS 15u
#define PBAM_SPI_INVENTORY_BANKS 11u
int PbamObserveInheritedSpi(const PbamGicObservationContext *,
 const PbamGicObservationIo *,PbamGicObservation *);
uint64_t PbamInheritedSpiAddress(unsigned);
