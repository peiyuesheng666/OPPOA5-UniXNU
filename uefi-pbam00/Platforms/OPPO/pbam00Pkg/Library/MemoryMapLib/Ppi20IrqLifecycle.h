/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
/* Explicit bounded diagnostic, NOT a TimerArch protocol or a security owner.
 * Native adapter must prove actual FDT, page-table/journal ownership first.
 * No IGROUPR/CTLR/priority/target/trigger/guard writes. Only PPI20 W1S/W1C,
 * owned IAR20/EOI20 and temporary virtual timer compare/control are allowed.
 * All callbacks are synchronous, primary-CPU-only and remain live throughout.
 */
#include <stdint.h>
#define PPI20_D 0x0b000000ULL
#define PPI20_C 0x0b002000ULL
#define PPI20_BIT (1u<<20)
#define PPI20_HZ 19200000ULL
#define PPI20_EXPECTED_FLAGS 0x3ffffu
enum {PPI20_CNT=0,PPI20_CTL=1,PPI20_CVAL=2,PPI20_DAIF=3};
enum {PPI20_F_PREFLIGHT=0,PPI20_F_HOOK,PPI20_F_ROUTE,PPI20_F_RW,
 PPI20_F_ARMED,PPI20_F_IRQ,PPI20_F_IAR,PPI20_F_CONTEXT,PPI20_F_OFF,
 PPI20_F_EOI,PPI20_F_WAIT,PPI20_F_TIMER_RESTORED,PPI20_F_PPI_RESTORED,
 PPI20_F_DAIF_RESTORED,PPI20_F_UNHOOK,PPI20_F_RO,PPI20_F_ENABLES,PPI20_F_TIME};
enum {PPI20_OK=0,PPI20_BAD_ARG=1,PPI20_IO=2,PPI20_PREFLIGHT=3,
 PPI20_HOOK=4,PPI20_ROUTE=5,PPI20_MAPPING=6,PPI20_ENABLE=7,
 PPI20_TIMEOUT=8,PPI20_UNEXPECTED=9,PPI20_CONTEXT=10,PPI20_EARLY=11,
 PPI20_CLEANUP=12};
struct PbamPpi20Context;
typedef struct {
 void *opaque;
 int (*read32)(void *,uint64_t,uint32_t *);
 int (*write32)(void *,uint64_t,uint32_t);
 int (*read_sys)(void *,unsigned,uint64_t *);
 int (*write_sys)(void *,unsigned,uint64_t);
 int (*map)(void *,int); /*1 promote exactly the already-qualified2 pages;0 RO*/
 int (*hook)(void *,int); /*1 original CpuArch register IRQ;0 unregister OWN hook*/
 int (*mask_irq)(void *); /*set I only, never F/A/D or any watchdog*/
 int (*wait_irq)(void *,struct PbamPpi20Context *,uint64_t);
 int (*checkpoint)(void *,const struct PbamPpi20Context *);
} PbamPpi20Ops;
typedef struct PbamPpi20Context {
 /* Assembly waits on this FIRST word; native wrapper static-asserts offset0. */
 volatile uint32_t irq_count;
 uint32_t flags,error,phase,failed_phase;
 uint32_t initial_enable,initial_pending,final_enable,final_pending,final_active;
 uint32_t iar;uint64_t elr,spsr,initial_ctl,final_ctl,initial_cval;
 uint64_t window_start,window_end,expected_deadline,target,irq_count_at;
 uint64_t route_ticks,irq_ticks,start,guarded_counter_limit;
 unsigned timer_touched,enable_maybe,rw_attempted,rw_verified,hooked,own_pending;
 unsigned in_handler,stage,iar_reads,eoi_writes;
 /* Passive first-refusal evidence; zero unless a preflight comparison fails.
  * Register address or reserved system-state key + observed32. No extra I/O.
  * Existing early-refusal a/b fields are opaque diagnostic values; legacy
  * records retain their original error/flags values and are not reinterpreted.
  */
 uint32_t preflight_key,preflight_observed;
 PbamPpi20Ops ops;
} PbamPpi20Context;
/* Context initialized to zero; window bounds supplied from actual native asm.
 * The core obtains ALL hardware observations using callbacks, never fixture
 * booleans. Readable nonsecure/group/RAZ values alone confer no ownership.
 */
int PbamPpi20Run(PbamPpi20Context *,const PbamPpi20Ops *,uint64_t,uint64_t);
/* Only registered native IRQ callback calls this; never skips/edits an ELR.
 * Native callback always masks I in saved SPSR before ERET, even on failure.
 */
void PbamPpi20OnIrq(PbamPpi20Context *,unsigned,uint64_t,uint64_t,uint64_t,uint64_t);
