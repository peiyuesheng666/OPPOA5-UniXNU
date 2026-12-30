/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "GicStateSnapshot.h"
/* DEBUG route qualification ONLY. No GIC writes, IAR, EOI, IRQ unmask,
 * exception hook, TimerArch, guard operations or ownership assertion.
 * Native adapter must prove board/FDT/RO-XN MMIO/journal/HOB/CPU context.
 * All input/output/callback storage nonaliasing owned normal RAM. */
#define PBAM_ROUTE_BIT (1u<<20)
#define PBAM_ROUTE_HZ 19200000ULL
#define PBAM_ROUTE_EXPECTED_FLAGS 0x1ffu
enum {ROUTE_CNT=0,ROUTE_CTL=1,ROUTE_CVAL=2,ROUTE_DAIF=3};
enum {ROUTE_OK=0,ROUTE_INVALID,ROUTE_CONTEXT,ROUTE_IO,ROUTE_PREFLIGHT,
 ROUTE_COUNTER,ROUTE_ASSERT,ROUTE_DEASSERT,ROUTE_RESTORE,ROUTE_PUBLISH};
typedef struct {
 void *context;
 int (*read32)(void *,uint64_t,uint32_t *);
 int (*read_sys)(void *,unsigned,uint64_t *);
 /* Only CTL and CVAL; the native adapter must independently whitelist. */
 int (*write_sys)(void *,unsigned,uint64_t);
 int (*publish5)(void *,unsigned,const uint32_t [5]);
} PbamMaskedRouteIo;
typedef struct {
 uint64_t initial_ctl,initial_cval,final_ctl,final_cval,start,target,last_count;
 uint32_t flags,error,cleanup_error,phase,published,timer_touched;
 uint32_t initial_pending,initial_active,last_pending,assert_ctl,assert_ticks;
 uint32_t poll_iterations,clear_iterations,enable_changed_banks,enable_xor_or;
 uint32_t initial_enable[11],preflight_key,preflight_value;
} PbamMaskedRoute;
/* FLAGS: preflight,armed,asserted,off,pending-low,restored,DAIF,enable,time.
 * Bitfields are diagnostic code assertions, never evidence of physical origin.
 * Full control0/2 and CVAL are restored on each reachable post-write path.
 * Uncertain I/O/abort/frozenCPU may prevent cleanup; no rescue guarantee.
 * Sequential snapshots do NOT prove temporal stability/security ownership. */
int PbamMaskedTimerRoute(const PbamGicObservationContext *,const PbamMaskedRouteIo *,PbamMaskedRoute *);
