#pragma once
#include "ArchPhaseTiming.h"
/* Opt-in debug serialization. No new memory reads/writes, MMIO or guard calls.
 * Guard/FV stages already encode phase 1/2; their word0 instead carries the
 * runtime _start/stack_top linker address. Keep the full 64-bit counter and Hz.
 * The distinct tag prevents old consumers treating an address as a phase.
 * These bounds are NOT evidence of whole-Image ownership or DMA quiescence. */
#define PBAM_SHIM_SPAN_TIMING_TAG 0x41355354u
static inline int PbamShimSpanTimingReplace(unsigned data[5],unsigned phase,
    unsigned long long start,unsigned long long stack_top) {
    if (!data || (phase!=1 && phase!=2) || data[0]!=phase ||
        data[4]!=PBAM_TIMING_TAG || !data[3] || data[3]>1000000000u ||
        !start || start>=stack_top || stack_top>0xffffffffULL ||
        ((start|stack_top)&4095)) return 0;
    data[0]=(unsigned)(phase==1?start:stack_top);
    data[4]=PBAM_SHIM_SPAN_TIMING_TAG;
    return 1;
}
#ifdef PBAM_SHIM_SPAN_TIMING
#if !defined(PBAM_NATIVE_SCANOUT32) || !defined(PBAM_BOARD_ENTRY) || !defined(PBAM_DEBUG_GUARD)
#error Shim span serialization requires the guarded native32 BootShim only
#endif
extern unsigned char _start[],stack_top[];
__attribute__((noinline)) static int PbamShimSpanTimingObserve(unsigned data[5],unsigned phase) {
    /* The native entry accepts only EL1, MMU/D-cache off. This helper is called
     * only for the guard and FV records before SEC. The position-independent
     * linker references must be independently checked in the linked artifact. */
    unsigned long long start,top;
    /* ADR (not compiler ADRP+ADD) also observes a malformed non-page-aligned
     * placement honestly. The linker rejects a helper more than 1MiB away. */
    __asm__ volatile ("adr %0, _start\n adr %1, stack_top"
                      : "=r"(start), "=r"(top));
    return PbamShimSpanTimingReplace(data,phase,start,top);
}
#endif
