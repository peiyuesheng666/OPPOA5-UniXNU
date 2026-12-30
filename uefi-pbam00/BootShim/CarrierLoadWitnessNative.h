// SPDX-License-Identifier: BSD-2-Clause-Patent
#if !defined(PBAM_CARRIER_LOAD_WITNESS) || !defined(PBAM_EXPANDED_CARRIER) || !defined(PBAM_GUARD_EPOCH) || !defined(PBAM_RECLAIM_SLOT0) || defined(MDEPKG_NDEBUG)
#error Explicit guarded DEBUG expanded source diagnostic only
#endif
#include "CarrierLoadWitness.h"
#include "CarrierLoadWitnessRanges.h"
/* Included only after source types and descriptor/journal/epoch headers. */
typedef struct { Phys base; } PbamNativeWitnessContext;
static int PbamLoadWitnessPhysicalRead(void *context,unsigned rva,unsigned *value) {
 const PbamNativeWitnessContext *c=context;
 if(!c || !value || c->base!=0x10080000ULL || (rva&3))return 0;
 int allowed=0;
 for(unsigned i=0;i<PBAM_LOAD_WITNESS_RUNS;i++)
  if(rva>=PbamLoadWitnessRanges[i][0] && rva<PbamLoadWitnessRanges[i][1])allowed=1;
 if(!allowed)return 0;
 *value=*(const volatile unsigned *)(unsigned long)(c->base+rva);return 1;
}
static int PbamLoadWitnessClock(void *context,PbamWitnessTick *out) {
 (void)context;return PbamGuardEpochClockBeforeMmu(0,out);
}
__attribute__((noinline)) static int PbamRunCarrierLoadWitness(const void *dt,
 const PbamCarrierImageObservation *source,Phys slot,const unsigned trace[8]) {
 const PbamImageBuild expected=PBAM_IMAGE_BUILD_EXPECTED;
 PbamImageBinding binding;PbamGuardEpoch epoch;PbamWitnessTick now=0;
 const volatile unsigned *log=(const volatile unsigned *)(unsigned long)BOARD_LOG;
 if(!PbamCarrierImageObservationValid(source) || source->plan.image.base!=0x10080000ULL ||
    source->plan.image.end!=0x13400000ULL || trace[6]!=expected.nonce || trace[7]!=~expected.nonce ||
    !PbamBindNativeImageRun(log,(Phys)dt,fdt_totalsize(dt),slot,0x41354732u,&expected,&binding) ||
    !PbamGuardEpochClockBeforeMmu(0,&now) ||
    !PbamReadGuardEpoch(log,1024,&binding,now,&epoch))return 0;
 unsigned bytes=0;for(unsigned i=0;i<PBAM_LOAD_WITNESS_RUNS;i++)bytes+=PbamLoadWitnessRanges[i][1]-PbamLoadWitnessRanges[i][0];
 const unsigned intent[5]={0x10080000u,0x13400000u,bytes,PBAM_LOAD_WITNESS_RUNS,1u};
 if(!PbamDisplayLine((volatile unsigned *)(unsigned long)slot,4096,trace,0x413557e0u,intent))return 0;
 PbamNativeWitnessContext ctx={source->plan.image.base};PbamWitnessResult result;
 int ok=PbamCheckCarrierLoadWitness(expected.nonce,epoch.Deadline,
  PbamLoadWitnessPhysicalRead,PbamLoadWitnessClock,&ctx,&result);
 const unsigned values[5]={result.code,result.words_checked,result.first_bad_rva,result.expected,result.observed};
 const unsigned times[5]={(unsigned)result.started,(unsigned)(result.started>>32),(unsigned)result.finished,(unsigned)(result.finished>>32),PBAM_GUARD_EPOCH_HZ};
 if(!PbamDisplayLine((volatile unsigned *)(unsigned long)slot,4096,trace,0x413557e1u,values))return 0;
 if(!PbamDisplayLine((volatile unsigned *)(unsigned long)slot,4096,trace,0x413557e2u,times))return 0;
 return ok;
}
