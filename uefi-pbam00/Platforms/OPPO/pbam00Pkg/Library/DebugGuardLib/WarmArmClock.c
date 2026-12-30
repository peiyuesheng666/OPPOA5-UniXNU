/* No EL transitions, timer programming, cache controls, MMIO or security changes. */
#if defined(PBAM_DEBUG_GUARD) && defined(PBAM_WARM_ROUTE_EXPERIMENT)
#include "WarmPonAdapter.h"
#if !defined(__aarch64__)
#error Architectural-counter callbacks require AArch64
#endif
static int frequency(void *ctx,uint64_t *value) {
    (void)ctx;
    unsigned long el;
    __asm__ volatile("mrs %0, CurrentEL":"=r"(el));
    if (el!=4 && el!=8) return PON_UNSUPPORTED;
    __asm__ volatile("mrs %0, cntfrq_el0":"=r"(*value));
    return PON_OK;
}
static int counter(void *ctx,uint64_t *value) {
    (void)ctx;
    __asm__ volatile("isb\n mrs %0, cntvct_el0":"=r"(*value)::"memory");
    return PON_OK;
}
void PbamWarmArmClock(WarmClock *clock) {
    if (!clock) return;
    /* Explicit PC-relative function addresses; no static absolute-pointer table. */
    clock->ctx=0;
    clock->frequency=frequency;
    clock->counter=counter;
    clock->max_polls=1000000;
}
#endif
