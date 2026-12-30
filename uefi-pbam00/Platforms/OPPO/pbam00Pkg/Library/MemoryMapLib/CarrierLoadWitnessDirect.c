// SPDX-License-Identifier: BSD-2-Clause-Patent
#if !defined(PBAM_CARRIER_LOAD_WITNESS_COMPACT) || !defined(PBAM_WITNESS_DIRECT_READER) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG compact-v2 direct-reader diagnostic only
#endif
#include "CarrierLoadWitnessDirect.h"
#include "CarrierLoadWitnessRanges.h"
#define IMAGE_BYTES 0x3380000u
#define PAGE 4096u
/* Inlining allows the compiler to keep the private word count in registers.
 * The clock receives context and a tick output, NEVER this result address.
 */
static __attribute__((always_inline)) inline int direct_tick(
 PbamWitnessClock clock,void *ctx,PbamWitnessTick deadline,PbamWitnessResult *r) {
 PbamWitnessTick now=0;
 if(clock(ctx,&now)!=1 || !now || (r->finished && now<r->finished)) {
  r->code=PBAM_WITNESS_CLOCK;return 0;
 }
 r->finished=now;
 if(now>=deadline){r->code=PBAM_WITNESS_EXPIRED;return 0;}
 return 1;
}
int PbamCheckDirectCarrierLoadWitness(unsigned nonce,PbamWitnessTick deadline,
 unsigned long long base,PbamWitnessClock clock,void *context,
 PbamWitnessResult *out) {
 if(!out)return 0;
 PbamWitnessResult r={.code=PBAM_WITNESS_ARGUMENT};
 int ok=0;
 if(!nonce || !deadline || !clock || base!=0x10080000ULL ||
    !PBAM_LOAD_WITNESS_RUNS || PBAM_LOAD_WITNESS_RUNS>64u)goto done;
 /* Prove all source word addresses BEFORE any source read. No partial table
  * acceptance; every run must be page aligned, within Image and disjoint.
  * base+IMAGE_BYTES is exactly 0x13400000, so pointer addition cannot wrap.
  */
 for(unsigned i=0;i<PBAM_LOAD_WITNESS_RUNS;i++) {
  unsigned a=PbamLoadWitnessRanges[i][0],z=PbamLoadWitnessRanges[i][1];
  if(a>=z || z>IMAGE_BYTES || ((a|z)&(PAGE-1)) ||
     (i && a<=PbamLoadWitnessRanges[i-1][1])) {
   r.code=PBAM_WITNESS_TABLE;goto done;
  }
 }
 if(!direct_tick(clock,context,deadline,&r))goto done;
 r.started=r.finished;
 for(unsigned i=0;i<PBAM_LOAD_WITNESS_RUNS;i++) {
  for(unsigned rva=PbamLoadWitnessRanges[i][0];
      rva<PbamLoadWitnessRanges[i][1];rva+=4u) {
   if(!(rva&(PAGE-1)) && !direct_tick(clock,context,deadline,&r))goto done;
   unsigned expected=(nonce^0xa53571e9u)+(rva/4u);
   unsigned actual=*(const volatile unsigned *)(unsigned long)(base+rva);
   r.words_checked++;
   if(actual!=expected) {
    r.code=PBAM_WITNESS_MISMATCH;r.first_bad_rva=rva;
    r.expected=expected;r.observed=actual;goto done;
   }
  }
 }
 if(!direct_tick(clock,context,deadline,&r))goto done;
 r.code=PBAM_WITNESS_OK;ok=1;
done:
 *out=r;
 return ok;
}
