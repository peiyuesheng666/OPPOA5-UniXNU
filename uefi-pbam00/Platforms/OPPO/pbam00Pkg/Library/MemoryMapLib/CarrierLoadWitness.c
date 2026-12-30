// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "CarrierLoadWitness.h"
#include "CarrierLoadWitnessRanges.h"
#define IMAGE_BYTES 0x3380000u
#define PAGE 4096u
static int tick(PbamWitnessClock clock,void *ctx,PbamWitnessTick deadline,
 PbamWitnessResult *r) {
 PbamWitnessTick now=0;
 if(clock(ctx,&now)!=1 || !now || (r->finished && now<r->finished)) {
  r->code=PBAM_WITNESS_CLOCK;return 0;
 }
 r->finished=now;
 if(now>=deadline){r->code=PBAM_WITNESS_EXPIRED;return 0;}
 return 1;
}
int PbamCheckCarrierLoadWitness(unsigned nonce,PbamWitnessTick deadline,
 PbamWitnessRead read_word,PbamWitnessClock clock,void *ctx,PbamWitnessResult *out) {
 if(!out)return 0;
 *out=(PbamWitnessResult){.code=PBAM_WITNESS_ARGUMENT};
 if(!nonce || !deadline || !read_word || !clock || !PBAM_LOAD_WITNESS_RUNS || PBAM_LOAD_WITNESS_RUNS>64u)return 0;
 /* Validate the ENTIRE immutable table before the first source read. */
 for(unsigned i=0;i<PBAM_LOAD_WITNESS_RUNS;i++) {
  unsigned a=PbamLoadWitnessRanges[i][0],z=PbamLoadWitnessRanges[i][1];
  if(a>=z || z>IMAGE_BYTES || ((a|z)&(PAGE-1)) ||
     (i && a<=PbamLoadWitnessRanges[i-1][1])){out->code=PBAM_WITNESS_TABLE;return 0;}
 }
 if(!tick(clock,ctx,deadline,out))return 0;
 out->started=out->finished;
 for(unsigned i=0;i<PBAM_LOAD_WITNESS_RUNS;i++) {
  for(unsigned rva=PbamLoadWitnessRanges[i][0];rva<PbamLoadWitnessRanges[i][1];rva+=4u) {
   if(!(rva&(PAGE-1)) && !tick(clock,ctx,deadline,out))return 0;
   unsigned actual=0,expected=(nonce^0xa53571e9u)+(rva/4u)*0x9e3779b1u;
   if(read_word(ctx,rva,&actual)!=1){out->code=PBAM_WITNESS_READ;out->first_bad_rva=rva;return 0;}
   out->words_checked++;
   if(actual!=expected){out->code=PBAM_WITNESS_MISMATCH;out->first_bad_rva=rva;out->expected=expected;out->observed=actual;return 0;}
  }
 }
 if(!tick(clock,ctx,deadline,out))return 0;
 out->code=PBAM_WITNESS_OK;return 1;
}
