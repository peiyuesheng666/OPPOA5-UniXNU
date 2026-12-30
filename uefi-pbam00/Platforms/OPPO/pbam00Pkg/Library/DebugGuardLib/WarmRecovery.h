#pragma once
#if defined(PBAM_DEBUG_GUARD) && defined(PBAM_WARM_ROUTE_EXPERIMENT)
#include <stdint.h>
/* Byte-register callbacks must already be bound to validated primary SID0/PID8.
 * No backend is bound here. A successful readback is NOT a verified reset route.
 * An error after any write can leave PMIC state changed: do not retry or arm WDT.
 */
typedef struct {
    void *ctx;
    int (*read8)(void *,unsigned offset,unsigned *value);
    int (*write8)(void *,unsigned offset,unsigned value);
    int (*delay_us)(void *,unsigned microseconds);
} WarmIo;
typedef struct {
    unsigned subtype, revision, enable_offset;
    unsigned original_ctl, original_enable, original_reason;
    unsigned writes_attempted, writes_verified, may_have_changed;
    unsigned completed;
    int cause;
} WarmResult;
int PbamPreparePrimaryWarmRecovery(const WarmIo *,WarmResult *);
/* Separate callback binding must be validated SID2/PID8 PMI632. This Gen2 path
 * never reads/writes reboot-reason spare; original_reason remains zero. */
int PbamPrepareSecondaryWarmReset(const WarmIo *,WarmResult *);
#endif
