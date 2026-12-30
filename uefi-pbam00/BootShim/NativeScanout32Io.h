#pragma once
/* Explicit physical implementation, not linked by any default/header test.
 * Independent caller must own enlarged splash span and exclusions, arm the
 * one-shot guard and commit a journal intent BEFORE using these callbacks.
 * No reads of pixels or MMIO, no exception recovery and no retries. */
#if !defined(__aarch64__) || !defined(PBAM_NATIVE_SCANOUT32) || \
 !defined(PBAM_SCANOUT_SNAPSHOT) || !defined(PBAM_SPLASH_HANDOFF) || \
 !defined(PBAM_SPLASH_MARKER) || !defined(PBAM_DEBUG_GUARD) || \
 !defined(PBAM_RECLAIM_SLOT0) || !defined(PBAM_SPLASH_MARKER_JOURNAL)
#error Physical native32 backend requires explicit guarded native32 debug profile
#endif
#include "NativeScanout32.h"
__attribute__((noinline)) static int PbamNative32PhysicalCpu(void) {
 unsigned long long el,sctlr;
 __asm__ volatile("mrs %0, CurrentEL":"=r"(el)::"memory");
 if(el!=4)return 0;
 __asm__ volatile("mrs %0, sctlr_el1":"=r"(sctlr)::"memory");
 return !(sctlr&5);
}
__attribute__((noinline)) static int PbamNative32PhysicalPixel(void *ctx,
 unsigned long long address,unsigned value) {
 (void)ctx;
 if(!PbamNative32PixelAddress(address) || !PbamNative32PhysicalCpu())return 0;
 /* Store full BGRX word only. A final barrier precedes any format change. */
 *(volatile unsigned *)(unsigned long)address=value;return 1;
}
__attribute__((noinline)) static int PbamNative32PhysicalRegister(void *ctx,
 unsigned long long address,unsigned value) {
 (void)ctx;
 if(!PbamNative32RegisterPair(address,value) || !PbamNative32PhysicalCpu())return 0;
 __asm__ volatile("dsb sy":::"memory");
 *(volatile unsigned *)(unsigned long)address=value;
 __asm__ volatile("dsb sy":::"memory");return 1;
}
__attribute__((noinline)) static int PbamNative32PhysicalBarrier(void *ctx) {
 (void)ctx;
 if(!PbamNative32PhysicalCpu())return 0;
 __asm__ volatile("dsb sy":::"memory");return 1;
}
