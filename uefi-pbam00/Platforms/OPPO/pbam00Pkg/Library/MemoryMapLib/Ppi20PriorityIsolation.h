/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <stdint.h>
/* Independent DEBUG IRQ prerequisite, not a TimerArch/IRQ controller provider.
 * Preserve inherited enables/priorities. Own disabled PPI20 only: STRB priority
 * 0xa0->0x80; CPU0 PMR 0xf0->0x90. No IAR/EOI/enable/pending/security/group/
 * trigger/guard/DAIF write here. Caller owns Device mappings and IRQ lifecycle.
 * Callbacks are synchronous; uncertain attempts consumed, never retried.
 */
#define PBAM_ISO_D 0x0b000000ULL
#define PBAM_ISO_C 0x0b002000ULL
#define PBAM_ISO_BIT (1u<<20)
#define PBAM_ISO_PRIORITY 0x80u
#define PBAM_ISO_PMR 0x90u
#define PBAM_ISO_HZ 19200000ULL
enum {ISO_OK=0,ISO_INVALID=1,ISO_CONTEXT=2,ISO_IO=3,ISO_BASELINE=4,
      ISO_ISOLATION=5,ISO_CLEANUP=6,ISO_STATE=7};
enum {ISO_F_BASELINE=1u,ISO_F_PMR=2u,ISO_F_PRIORITY=4u,ISO_F_VERIFIED=8u,
      ISO_F_PRIORITY_RESTORED=16u,ISO_F_PMR_RESTORED=32u,
      ISO_F_FINAL_BASELINE=64u};
typedef struct {uint64_t current_el,daif,mpidr,hz,ctl;} PbamIsoCpu;
typedef struct {
 void *opaque;
 int (*cpu)(void *,PbamIsoCpu *);
 int (*read32)(void *,uint64_t,uint32_t *);
 int (*write32)(void *,uint64_t,uint32_t);
 int (*write8)(void *,uint64_t,uint8_t);
} PbamIsoOps;
typedef struct {
 PbamIsoOps ops;
 uint32_t state,error,cleanup_error,flags,failed_key,failed_value;
 uint32_t priority_words[6],original_pmr;
 unsigned pmr_attempted,priority_attempted,finish_attempted;
 unsigned pmr_restore_attempted,priority_restore_attempted;
 unsigned observations;
} PbamPriorityIsolation;
/* Requires zero/new owned context. Begin completes or performs one bounded
 * restoration attempt before returning failure. Finish at most once; no retry.
 */
int PbamPriorityBegin(PbamPriorityIsolation *,const PbamIsoOps *);
/* Called with CPU IRQ masked immediately before caller's explicit IRQ window.
 * armed=1 requires PPI20 enabled and CNTV_CTL=1/5; armed=0 disabled/source-off.
 * Unknown HPPIR is refusal. Never reads IAR or consumes another interrupt.
 */
int PbamPriorityCheck(PbamPriorityIsolation *,unsigned armed);
/* Caller MUST first mask CPU IRQ, stop timer, disable/deactivate/clear OWN PPI.
 * Unsafe/unknown live context refuses writes and reports incomplete cleanup.
 * Hardware abort/CPU freeze/concurrent firmware mutation cannot be rescued here.
 */
int PbamPriorityFinish(PbamPriorityIsolation *);
