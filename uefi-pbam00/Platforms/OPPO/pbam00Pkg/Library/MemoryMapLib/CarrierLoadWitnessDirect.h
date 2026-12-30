// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "CarrierLoadWitness.h"
/* Native compact-v2 diagnostic only. The source base/table are immutable for
 * this call. clock supplies ticks only; it must not inspect/change the private
 * result or source. The production caller uses GuardEpochClockBeforeMmu.
 * out is caller-owned stack outside the validated source runs.
 * This is not a RAM grant, mapper, MMU transition or cache enable operation.
 */
int PbamCheckDirectCarrierLoadWitness(unsigned nonce,PbamWitnessTick deadline,
 unsigned long long base,PbamWitnessClock clock,void *context,
 PbamWitnessResult *out);
