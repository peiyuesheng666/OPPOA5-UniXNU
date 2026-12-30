#pragma once
#if defined(PBAM_NATIVE32_EXTENDED_GUARD) && (!defined(PBAM_DEBUG_GUARD) ||  !defined(PBAM_NATIVE_SCANOUT32) || !defined(PBAM_BOARD_ENTRY) ||  !defined(PBAM_RECLAIM_SLOT0) || !defined(PBAM_SPLASH_MARKER_JOURNAL))
#error Extended guard requires explicit native32 debug board journal profile
#endif
#ifdef PBAM_DEBUG_GUARD
/* Fixed bounded experiment, never a pet/disable path. Keep both tick values
 * within the reference watchdog's 20-bit count range. Frequency unmeasured. */
#ifdef PBAM_NATIVE32_EXTENDED_GUARD
#define PBAM_GUARD_BARK_SECONDS 28u
#define PBAM_GUARD_BITE_SECONDS 31u
#else
#define PBAM_GUARD_BARK_SECONDS 20u
#define PBAM_GUARD_BITE_SECONDS 23u
#endif
#if PBAM_GUARD_BITE_SECONDS * 32765u > 0xfffffu
#error Guard deadline exceeds conservative 20-bit count range
#endif
/* Caller validates board and live handoff first. All callbacks are mandatory.
 * Accessors must be ordered and include device barriers. Never retry a failure. */
typedef struct {
    int (*verify_recovery_contract)(void);
    int (*read32)(unsigned address, unsigned *value);
    int (*write32)(unsigned address, unsigned value);
    int (*prearm_recovery)(void); /* after timer readback, before enable */
    int (*reset_to_recovery)(void); /* PSCI SYSTEM_RESET; expected not to return */
} GuardIo;
int PbamArmDebugGuard(const void *dt, unsigned length, const GuardIo *io);
#endif
