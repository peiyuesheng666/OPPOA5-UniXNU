/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "Ppi20PriorityIsolation.h"
#include "TimerCadence.h"
/* Persistent owned-PPI20 engine, no direct MMIO/DAIF/boot-service calls.
 * Native adapter must first prove runtime FDT/owned MMU topology, establish
 * the same two RO GIC mappings, serialize calls with I masked on CPU0 EL1,
 * and use original CpuArch registration/frame/ERET. Callback success is an
 * observed completed effect; a failed effect may have happened. Never retry
 * an uncertain IAR/EOI/off/disable/clear. Error latches block future service
 * operations; Close is a separately bounded cleanup, not a restart.
 * No protocol is installed by this core. Test watchdog is untouched.
 */
enum {SV_CNT=0,SV_CTL=1,SV_CVAL=2};
enum {SV_NEW=0,SV_STARTING,SV_READY,SV_RUNNING,SV_FAULT,SV_CLOSING,SV_CLOSED};
enum {SV_OK=0,SV_ARGUMENT,SV_STATE,SV_CONTEXT,SV_IO,SV_BASELINE,SV_PRIORITY,SV_TIMER,SV_TOKEN,SV_CLEANUP};
typedef struct {
 PbamIsoOps gic;
 int (*read_sys)(void *,unsigned,uint64_t *);
 int (*write_sys)(void *,unsigned,uint64_t);
 int (*map)(void *,int);
 int (*hook)(void *,int);
} PbamTimerServiceOps;
typedef struct {
 PbamTimerServiceOps ops;
 PbamPriorityIsolation isolation;
 PbamTimerCadence cadence;
 uint64_t original_ctl,original_cval,irqs,last_iar,last_elr,last_spsr;
 unsigned state,error,cleanup_error,closed,running,in_irq,token;
 unsigned saved,map_attempted,map_ready,map_restore_attempted,hook_attempted,hooked,unhook_attempted;
 unsigned timer_touched,off_uncertain,disable_uncertain,clear_uncertain;
 unsigned close_attempted,restore_cval_attempted,restore_ctl_attempted;
 unsigned generation,iar_reads,eoi_writes,clear_writes,enable_writes,disable_writes;
} PbamTimerService;
int PbamTimerServiceOpen(PbamTimerService *,const PbamTimerServiceOps *);
/* Period0 disables the source/owned PPI without unmasking CPU IRQ. Nonzero
 * requests use the documented exact round-up cadence; GetPeriod must return
 * cadence.period_100ns, not the unrounded request. No notifications here. */
int PbamTimerServiceSetPeriod(PbamTimerService *,uint64_t);
/* Called from original native IRQ frame, before PI timer notification. On
 * success elapsed100ns can be sent once at TPL_HIGH_LEVEL. It is written only
 * after source-off/disable/EOI/own-clear/rearm succeeded. IAR is read once.
 * On failure native caller masks saved SPSR.I and performs no notification.
 * Never use an unknown token to send EOI or fake a delivered timer callback. */
int PbamTimerServiceIrq(PbamTimerService *,unsigned,uint64_t,uint64_t,uint64_t *);
/* At most once. Caller masks CPU IRQ before invoking, including EBS/unload.
 * closed=1 means cleanup observed complete; return remains failure if any
 * previous operation failed. Final full state needs adapter/runtime proof. */
int PbamTimerServiceClose(PbamTimerService *);
