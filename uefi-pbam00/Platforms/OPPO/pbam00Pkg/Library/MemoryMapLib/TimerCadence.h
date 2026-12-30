/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <stdint.h>
/* Board timer scheduling arithmetic, NOT an installed TimerArch provider.
 * Fixed measured PBAM00 CNTFRQ=19.2MHz; caller serializes at TPL_HIGH_LEVEL,
 * authenticates IRQ20, owns mappings/priority/EOI/CTL, and commits a prepared
 * state only after hardware programming succeeds. No device operation here.
 * Exact common quantum: 25 x 100ns = 48 counter ticks. Round UP, never early;
 * this deliberate PI-compatible rounding differs from upstream integer floor.
 * Valid requested period is 1..10^7 100ns units (up to one second).
 * No counter wrap assumed; reject overflow/early IRQ/backwards observations.
 */
#define PBAM_TIMER_U64_MAX (~(uint64_t)0)
#define PBAM_TIMER_HZ 19200000ULL
#define PBAM_TIMER_MAX_PERIOD 10000000ULL
#define PBAM_TIMER_PERIOD_QUANTUM 25ULL
#define PBAM_TIMER_TICK_QUANTUM 48ULL
typedef struct {
 uint64_t hz,period_100ns,ticks,deadline,last_count,deliveries;
} PbamTimerCadence;
enum {CADENCE_OK=0,CADENCE_ARGUMENT=1,CADENCE_STATE=2,CADENCE_TIME=3,CADENCE_OVERFLOW=4};
/* On failure, output and live state are unchanged. Output may alias old state.
 * Success merely prepares values; no protocol/hardware success is implied. */
int PbamTimerPrepare(uint64_t hz,uint64_t requested_100ns,uint64_t now,PbamTimerCadence *out);
int PbamTimerNext(const PbamTimerCadence *live,uint64_t now,PbamTimerCadence *out,uint64_t *elapsed_100ns,uint64_t *periods);
