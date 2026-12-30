/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "Ppi20PriorityIsolation.h"
/* Independent explicit DEBUG experiment. Not a TimerArch/controller driver.
 * No distributor/group/security/trigger/target or watchdog changes. Preserve
 * inherited SGI0..7 + SPI170/200/289. Priority component owns ONLY PPI20 byte
 * and CPU0 PMR. Each uncertain effect consumed once, never retried. */
#define I20_D PBAM_ISO_D
#define I20_C PBAM_ISO_C
#define I20_BIT PBAM_ISO_BIT
#define I20_HZ PBAM_ISO_HZ
#define I20_SUCCESS_FLAGS 0x3fffffu
enum {I20_CNT=0,I20_CTL,I20_CVAL,I20_DAIF};
enum {I20_PRE=1,I20_ROUTE,I20_MAP_CLEAR,I20_ISOLATE,I20_HOOK,I20_ARM,I20_WAIT,I20_CLEANUP};
enum {I20_OK=0,I20_ARGUMENT,I20_STATE,I20_IO,I20_BASELINE,I20_ROUTE_ERROR,
 I20_MAPPING,I20_PRIORITY,I20_HOOK_ERROR,I20_TIMEOUT,I20_TOKEN,I20_FRAME,I20_CLEANUP_ERROR};
enum {I20_F_PRE,I20_F_ROUTE,I20_F_RW,I20_F_ROUTE_CLEAR,I20_F_ISOLATION,
 I20_F_HOOK,I20_F_ARM,I20_F_IRQ,I20_F_IAR,I20_F_FRAME,I20_F_TIME,I20_F_SOURCE_OFF,
 I20_F_DISABLED,I20_F_EOI,I20_F_WAIT,I20_F_OWN_RESTORED,I20_F_PRIORITY_RESTORED,
 I20_F_TIMER_RESTORED,I20_F_UNHOOK,I20_F_RO,I20_F_CPU,I20_F_ENABLES};
struct PbamIsolatedIrq;
typedef struct {
 void *opaque;
 int (*cpu)(void *,PbamIsoCpu *);
 int (*read32)(void *,uint64_t,uint32_t *);
 int (*write32)(void *,uint64_t,uint32_t);
 int (*write8)(void *,uint64_t,uint8_t);
 int (*read_sys)(void *,unsigned,uint64_t *);
 int (*write_sys)(void *,unsigned,uint64_t);
 int (*map)(void *,int);
 /* Original CpuArch RegisterInterruptHandler is an atomic status API:
  * unsuccessful install leaves no handler; successful uninstall removes OWN
  * registration. Native wrapper must enforce no pre-existing controller. */
 int (*hook)(void *,int);
 int (*mask_irq)(void *);
 int (*wait_irq)(void *,struct PbamIsolatedIrq *,uint64_t);
 int (*checkpoint)(void *,const struct PbamIsolatedIrq *);
} PbamIsolatedIrqOps;
typedef struct PbamIsolatedIrq {
 volatile uint32_t irq_count; /* wait assembly observes FIRST word */
 uint32_t state,error,cleanup_error,phase,failed_phase,flags,failed_key,failed_value;
 uint32_t initial_enable,initial_pending,final_enable,final_pending,final_active,iar;
 uint64_t initial_ctl,initial_cval,final_ctl,final_cval;
 uint64_t window_start,window_end,start,target,deadline,counter_limit;
 uint64_t route_ticks,irq_ticks,elr,spsr;
 unsigned timer_touched,route_stop_attempted,irq_stop_attempted;
 unsigned map_attempted,rw_verified,route_clear_attempted,irq_clear_attempted;
 unsigned hook_attempted,hooked,unhook_attempted,wait_attempted,mask_attempted;
 unsigned enable_attempted,disable_attempted,iar_attempted,iar_accepted,eoi_attempted;
 unsigned restore_cval_attempted,restore_ctl_attempted,restore_map_attempted;
 unsigned in_handler,stage,source_off,ppi_disabled;
 PbamPriorityIsolation isolation;
 PbamIsolatedIrqOps ops;
} PbamIsolatedIrq;
/* Context must be zeroed and single-use. All observations are callbacks;
 * never fake the inherited enable bitmap to reuse an incompatible profile. */
int PbamIsolatedIrqRun(PbamIsolatedIrq *,const PbamIsolatedIrqOps *,uint64_t,uint64_t);
/* Original CpuArch frame/ELR/ERET only; native handler masks saved SPSR.I on
 * every return. Never EOI an unknown or uncertain token or edit saved ELR. */
void PbamIsolatedIrqOnIrq(PbamIsolatedIrq *,unsigned,uint64_t,uint64_t,uint64_t,uint64_t);
