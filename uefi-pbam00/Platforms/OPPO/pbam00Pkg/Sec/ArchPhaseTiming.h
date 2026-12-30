#pragma once
/* DEBUG native journal only. Same CNTVCT/CNTFRQ reads already used by
 * WarmArmClock: no timer programming, MMIO, feeding or guard deadline change.
 * Only private serialization payloads are changed, never BOARD_LOG/stages.
 * Tick scale is architecturally reported, not a measured watchdog clock. */
#ifdef PBAM_LATE_PHASE_TIMING
#include "LatePhaseTiming.h"
#endif
#define PBAM_TIMING_TAG 0x4135544du
static inline unsigned PbamTimingPhase(const volatile unsigned w[8]) {
#ifdef PBAM_LATE_PHASE_TIMING
    unsigned late=PbamLateTimingPhase(w);
    if (late) return late;
#endif
    if (w[5]>=0x41354e70u && w[5]<=0x41354e75u &&
        w[0]==w[5]-0x41354e70u+1 && !(w[1]|w[2]|w[3]|w[4]))
        return 33u+w[5]-0x41354e70u;
    if (w[1]|w[2]|w[3]|w[4]) return 0;
    if (!w[0]) {
        if (w[5]==0x41354732u) return 1;
        if (w[5]==0x41354631u) return 2;
        return 0;
    }
    if (w[0]!=0x41355331u) return 0;
    switch (w[5]) {
    case 0x41354631u: return 3;
    case 0x41354350u: return 4;
    case 0x41354832u: return 5;
    case 0x41354833u: return 6;
    case 0x41354831u: return 7;
    default:
        if (w[5]>=0x41354501u && w[5]<=0x41354505u)
            return 101u+w[5]-0x41354501u;
        return 0;
    }
}
static inline int PbamTimingPack(unsigned data[5],unsigned phase,
    unsigned long long ticks,unsigned long long hz) {
    if (!data || !hz || hz>1000000000ULL ||
        !((phase>=1 && phase<=7) || (phase>=33 && phase<=38) ||
#ifdef PBAM_LATE_PHASE_TIMING
          (phase>=8 && phase<=12) ||
#endif
          (phase>=101 && phase<=105))) return 0;
    data[0]=phase; data[1]=(unsigned)ticks; data[2]=(unsigned)(ticks>>32);
    data[3]=(unsigned)hz; data[4]=PBAM_TIMING_TAG;
    return 1;
}
#if defined(__aarch64__) && !defined(PBAM_TIMING_HOST_TEST)
__attribute__((noinline)) static int PbamTimingSample(unsigned data[5],unsigned phase) {
    unsigned long long el,hz,ticks;
    __asm__ volatile ("mrs %0, CurrentEL" : "=r"(el));
    if (el!=4 && el!=8) return 0;
    __asm__ volatile ("mrs %0, cntfrq_el0" : "=r"(hz));
    __asm__ volatile ("isb\n mrs %0, cntvct_el0" : "=r"(ticks) :: "memory");
    return PbamTimingPack(data,phase,ticks,hz);
}
#endif
