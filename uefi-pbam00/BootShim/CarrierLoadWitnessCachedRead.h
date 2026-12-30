// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#if !defined(PBAM_CARRIER_LOAD_WITNESS_COMPACT) || !defined(PBAM_WITNESS_CACHED_READER)
#error Explicit DEBUG compact witness cached-reader only
#endif
/* Private stack cache; no source writes, no change to volatile word load order.
 * Every cache miss proves the ENTIRE page lies within an immutable allowed run.
 * cached_page starts at ~0u, which cannot equal a page-aligned address.
 */
typedef struct { Phys base; unsigned cached_page; } PbamNativeWitnessContext;
static int PbamLoadWitnessPhysicalRead(void *context,unsigned rva,unsigned *value) {
 PbamNativeWitnessContext *c=context;
 if(!c || !value || c->base!=0x10080000ULL || (rva&3) || rva>=0x3380000u)return 0;
 unsigned page=rva&~4095u;
 if(page!=c->cached_page) {
  int allowed=0;
  for(unsigned i=0;i<PBAM_LOAD_WITNESS_RUNS;i++)
   if(page>=PbamLoadWitnessRanges[i][0] && page+4096u<=PbamLoadWitnessRanges[i][1])allowed=1;
  if(!allowed)return 0;
  c->cached_page=page;
 }
 *value=*(const volatile unsigned *)(unsigned long)(c->base+rva);return 1;
}
