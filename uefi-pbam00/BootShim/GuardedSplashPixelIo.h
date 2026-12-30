#pragma once
/* Explicit debug-only physical backend; NOT enabled by including marker tests.
 * Caller must own the empty journal, arm guard, publish intent and acquire fresh
 * same-boot display/context eligibility BEFORE the first pixel callback.
 * No exception recovery: an interconnect stall can defeat software progress.
 * MMU and D-cache must remain OFF; never changes translation or cache controls.
 */
#if !defined(__aarch64__) || !defined(PBAM_SPLASH_MARKER) || \
 !defined(PBAM_DEBUG_GUARD) || !defined(PBAM_RECLAIM_SLOT0) || \
 !defined(PBAM_SPLASH_MARKER_JOURNAL)
#error Physical marker backend requires explicit guarded debug marker profile
#endif
#include "GuardedSplashMarker.h"
__attribute__((noinline)) static int PbamMarkerPhysicalCpu(void *ctx,unsigned *el,
                                                         unsigned long long *sctlr) {
 (void)ctx;
 if (!el || !sctlr) return 0;
 unsigned long long level;
 __asm__ volatile ("mrs %0, CurrentEL":"=r"(level)::"memory");
 *el=(unsigned)level;
 if (*el!=4) return 0;
 __asm__ volatile ("mrs %0, sctlr_el1":"=r"(*sctlr)::"memory");
 return !(*sctlr&5);
}
__attribute__((noinline)) static int PbamMarkerPhysicalRegisters(void *ctx,
 unsigned long long address,unsigned *value) {
 unsigned el;unsigned long long sctlr;
 if (!value || (!PbamDisplayReadAddress(address) && !PbamMdpContextReadAddress(address)) ||
     !PbamMarkerPhysicalCpu(ctx,&el,&sctlr)) return 0;
 __asm__ volatile ("dsb sy":::"memory");
 *value=*(volatile unsigned *)(unsigned long)address;
 __asm__ volatile ("dsb sy":::"memory");
 return 1;
}
__attribute__((noinline)) static int PbamMarkerPhysicalWrite(void *ctx,
 unsigned long long address,unsigned char value) {
 unsigned el;unsigned long long sctlr;
 if (!PbamMarkerByteAddress(address) || !PbamMarkerPhysicalCpu(ctx,&el,&sctlr)) return 0;
 *(volatile unsigned char *)(unsigned long)address=value;
 __asm__ volatile ("dsb sy":::"memory");
 return 1;
}
__attribute__((noinline)) static int PbamMarkerPhysicalBarrier(void *ctx) {
 unsigned el;unsigned long long sctlr;
 if (!PbamMarkerPhysicalCpu(ctx,&el,&sctlr)) return 0;
 __asm__ volatile ("dsb sy":::"memory");
 return 1;
}

#ifdef PBAM_SCANOUT_SNAPSHOT
#ifndef PBAM_SPLASH_HANDOFF
#error Scanout snapshot requires the explicit marker handoff debug profile
#endif
#include "ScanoutSnapshot.h"
__attribute__((noinline)) static int PbamScanoutPhysicalRead(void *ctx,
 unsigned long long address,unsigned *value) {
 unsigned el;unsigned long long sctlr;
 if(!value || !PbamScanoutReadAddress(address) || !PbamMarkerPhysicalCpu(ctx,&el,&sctlr))return 0;
 __asm__ volatile("dsb sy":::"memory");
 *value=*(volatile unsigned *)(unsigned long)address;
 __asm__ volatile("dsb sy":::"memory");return 1;
}
#endif
