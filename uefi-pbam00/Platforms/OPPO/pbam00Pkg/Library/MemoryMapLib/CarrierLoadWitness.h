// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
/* A bounded, READ-ONLY source initialization diagnostic, not a destructive
 * RAM test, ownership authority or reclaim producer. No HOB/MMU/MMIO writes.
 * The native caller separately validates FDT/source/guard/journal binding.
 */
typedef unsigned long long PbamWitnessTick;
typedef int (*PbamWitnessRead)(void *,unsigned,unsigned *);
typedef int (*PbamWitnessClock)(void *,PbamWitnessTick *);
enum PbamWitnessCode { PBAM_WITNESS_OK=0,PBAM_WITNESS_ARGUMENT=1,
 PBAM_WITNESS_CLOCK=2,PBAM_WITNESS_EXPIRED=3,PBAM_WITNESS_READ=4,
 PBAM_WITNESS_MISMATCH=5,PBAM_WITNESS_TABLE=6 };
typedef struct {
 unsigned code,words_checked,first_bad_rva,expected,observed;
 PbamWitnessTick started,finished;
} PbamWitnessResult;
int PbamCheckCarrierLoadWitness(unsigned nonce,PbamWitnessTick deadline,
 PbamWitnessRead read_word,PbamWitnessClock clock,void *context,
 PbamWitnessResult *out);
