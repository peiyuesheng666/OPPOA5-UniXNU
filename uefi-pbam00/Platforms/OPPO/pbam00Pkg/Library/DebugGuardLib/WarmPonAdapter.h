#pragma once
#if defined(PBAM_DEBUG_GUARD) && defined(PBAM_WARM_ROUTE_EXPERIMENT)
#include <stdint.h>
#include "WarmRecovery.h"
#include "PonRecovery.h"
typedef struct {
    void *ctx;
    int (*frequency)(void *,uint64_t *);
    int (*counter)(void *,uint64_t *);
    unsigned max_polls; /* Must be nonzero. Budget, not an assumed clock rate. */
} WarmClock;
/* us=0 validates the clock callbacks before PMIC writes; no counter control writes.
 * A successful poll delay is not independent hardware frequency calibration. */
int PbamWarmCounterDelay(void *,unsigned us);
/* Binds only SID0/PID8 through existing permission-checked PonRecovery APIs.
 * Called by BoardRecoveryBackend only under the explicit warm experiment macro;
 * caller must validate target FDT/identity.
 * Does not reset, drop PS_HOLD, set IMEM or enable a watchdog. */
int PbamPrepareWarmViaPon(const PonIo *,WarmClock *,WarmResult *);
int PbamPrepareSecondaryWarmViaPon(const PonIo *,WarmClock *,WarmResult *);
typedef struct {
    WarmResult primary,secondary;
    unsigned preflight_passed,may_have_changed,completed;
    int cause;
} DualWarmResult;
/* Validates both targets/owners and a progressing delay before any PMIC write.
 * Rechecks each transaction. Still no promise of cross-PMIC atomicity/rollback. */
int PbamPrepareDualWarmViaPon(const PonIo *,WarmClock *,DualWarmResult *);
/* Populates clock with read-only architectural-counter callbacks.
 * The ARM callbacks are compiled, not executed, by the mock tests. */
void PbamWarmArmClock(WarmClock *);
#endif
