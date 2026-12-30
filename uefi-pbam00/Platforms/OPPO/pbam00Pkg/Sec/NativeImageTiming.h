#pragma once
#include "ArchPhaseTiming.h"
#include "NativeImageSource.h"
/* DEBUG only: stages already imply phases33..38. Keep full CNTVCT/Hz and
 * replace word0 with selected samples; no extra rows, reads, or guard calls.
 * Full producer validation is NOT a full header dump or DMA ownership proof. */
#define PBAM_IMAGE_TIMING_TAG 0x41354954u
#define PBAM_IMAGE_FAILURE 0x41354946u
static inline int PbamNativeImageTimingReplace(unsigned data[5],unsigned phase,
    const PbamNativeImageObservation *o) {
    if (!data || phase<33 || phase>38 || data[0]!=phase ||
        data[4]!=PBAM_TIMING_TAG || !data[3] || data[3]>1000000000u ||
        !PbamNativeImageObservationValid(o)) return 0;
    unsigned index=phase==33?0:phase==34?1:phase==35?4:phase==36?6:14;
    data[0]=phase==38?o->startup_instruction:o->header[index];
    data[4]=PBAM_IMAGE_TIMING_TAG;
    return 1;
}
#ifdef PBAM_NATIVE_IMAGE_SOURCE
#if !defined(PBAM_NATIVE_SCANOUT32) || !defined(PBAM_BOARD_ENTRY) || !defined(PBAM_DEBUG_GUARD) || !defined(PBAM_SHIM_SPAN_TIMING)
#error Image source diagnostic requires guarded native32 and runtime Shim bounds
#endif
#endif
