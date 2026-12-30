/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "MaskedTimerRoute.h"
/* Separate DEBUG pending-cleanup experiment. v1 stays read-only and unchanged.
 * Only one W1C of bit20 at GICD_ICPENDR0 after our timer is disabled/masked,
 * PPI20 is inactive and disabled, and DAIF remains 0x3c0. No group/security,
 * trigger, priority, enable, IAR/EOI or guard operation. Not IRQ ownership proof.
 */
#define PBAM_PENDING_CLEAR_ATTEMPTED (1u<<9)
#define PBAM_PENDING_MAPPING_RESTORED (1u<<10)
typedef struct {
 uint64_t current_el,daif,cntv_ctl,cntfrq,mpidr;
 unsigned runtime_binding_verified,distributor_rw_xn_identity_verified;
 unsigned cpu_interface_ro_xn_identity_verified;
} PbamMaskedPendingContext;
typedef struct {
 void *context;
 int (*read32)(void *,uint64_t,uint32_t *);
 int (*read_sys)(void *,unsigned,uint64_t *);
 int (*write_sys)(void *,unsigned,uint64_t);
 int (*publish5)(void *,unsigned,const uint32_t [5]);
 int (*write32)(void *,uint64_t,uint32_t);
} PbamMaskedPendingIo;
typedef struct {
 uint64_t initial_ctl,initial_cval,final_ctl,final_cval,start,target,last_count;
 uint32_t flags,error,cleanup_error,phase,published,timer_touched;
 uint32_t initial_pending,initial_active,last_pending,assert_ctl,assert_ticks;
 uint32_t poll_iterations,clear_iterations,enable_changed_banks,enable_xor_or;
 uint32_t initial_enable[11],preflight_key,preflight_value;
 uint32_t before_clear_pending,off_ctl,clear_writes;
} PbamMaskedPending;
/* Nonaliasing owned normal-RAM storage. Native callbacks independently gate
 * every write; an abort/frozen CPU can prevent cleanup. No rescue guarantee.
 * Three rows: initial state; assert/source-off state; final error/flags/CTL/
 * pending/clear-attempts. Raw final CVAL is NOT encoded. Mapping-restored bit10
 * is reserved for the native caller AFTER restoring distributor to RO/XN.
 */
int PbamMaskedTimerPending(const PbamMaskedPendingContext *,const PbamMaskedPendingIo *,PbamMaskedPending *);
