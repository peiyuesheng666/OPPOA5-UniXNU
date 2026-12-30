/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "DebugGuard.h"
#include "../MemoryMapLib/NativeImageHandoff.h"
/* Private owned BOARD_LOG extension; not pstore, authentication, ownership,
 * replay protection or proof of watchdog clock calibration. Trusted single-CPU
 * callers clear it in this boot before the one existing guard call. */
#define PBAM_GUARD_EPOCH_WORD 192u
#define PBAM_GUARD_EPOCH_WORDS 36u
#define PBAM_GUARD_EPOCH_MAGIC 0x41354745u
#define PBAM_GUARD_EPOCH_HZ 19200000ULL
#define PBAM_GUARD_EPOCH_TICKS (27ULL*PBAM_GUARD_EPOCH_HZ)
typedef unsigned long long PbamEpochTick;
typedef struct { PbamEpochTick Before,After,Deadline; } PbamGuardEpoch;
typedef int (*PbamEpochClock)(void *context,PbamEpochTick *value);
typedef int (*PbamEpochWrite)(void *context,unsigned word,unsigned value);
typedef int (*PbamEpochBarrier)(void *context);
int PbamBuildGuardEpoch(const PbamImageBinding *binding,PbamEpochTick before,
    PbamEpochTick after,unsigned out[PBAM_GUARD_EPOCH_WORDS]);
int PbamReadGuardEpoch(const volatile unsigned *owned_log,unsigned words,
    const PbamImageBinding *expected,PbamEpochTick now,PbamGuardEpoch *out);
#ifdef PBAM_DEBUG_GUARD
/* Once the trusted caller invokes this, the original guard is called exactly
 * once even if clear/sample/publication fails. New metadata failure must not
 * bypass the existing recovery guard. Never retries, rearms, pets or extends.
 * This interface has no RAM ownership, MMU, DMA or XNU side effects. */
int PbamArmGuardWithEpoch(const void *dt,unsigned length,const GuardIo *guard,
    const PbamImageBinding *binding,PbamEpochClock clock,PbamEpochWrite write,
    PbamEpochBarrier barrier,void *context);
#endif
