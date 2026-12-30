#pragma once
#ifndef PBAM_MDP_SMMU_JOURNAL
#error Explicit MDP SMMU diagnostic profile required
#endif
#define PBAM_SMMU_INTENT 0x41355349u
#define PBAM_SMMU_HEADER 0x41355348u
#define PBAM_SMMU_META 0x4135534du
#define PBAM_SMMU_ROW0 0x41355360u
static int PbamSmmuLine(volatile unsigned *slot,unsigned capacity,const unsigned *trace,
                        unsigned code,const unsigned data[5]) {
 if (!trace || !data) return 0;
 unsigned words[8];
 for (unsigned i=0;i<5;i++) words[i]=data[i];
 words[5]=code;words[6]=trace[6];words[7]=trace[7];
 return journal_append(slot,capacity,(const volatile unsigned char *)words);
}
static inline int PbamSmmuIntent(volatile unsigned *slot,unsigned capacity,const unsigned *trace) {
 const unsigned zero[5]={0};
 return PbamSmmuLine(slot,capacity,trace,PBAM_SMMU_INTENT,zero);
}
static int PbamSmmuPublish(volatile unsigned *slot,unsigned capacity,const unsigned *trace,
                           const PbamMdpSmmuSample *s,unsigned completed) {
 if (!s || completed>1 || s->stored>4 || s->layout_supported>1 || s->scan_complete>1 ||
     (s->global_valid!=0 && s->global_valid!=1 && s->global_valid!=3 && s->global_valid!=7)) return 0;
 unsigned header[5]={s->id0,s->id1,s->cr0,s->global_valid,completed};
 unsigned meta[5]={s->groups,s->scanned,s->matches,s->stored,s->layout_supported|(s->scan_complete<<1)};
 if (!PbamSmmuLine(slot,capacity,trace,PBAM_SMMU_HEADER,header) ||
     !PbamSmmuLine(slot,capacity,trace,PBAM_SMMU_META,meta)) return 0;
 unsigned flat[15]={0};
 for (unsigned i=0;i<4;i++) {
  flat[3*i]=s->match[i].index;flat[3*i+1]=s->match[i].smr;flat[3*i+2]=s->match[i].s2cr;
 }
 for (unsigned i=0;i<3;i++)
  if (!PbamSmmuLine(slot,capacity,trace,PBAM_SMMU_ROW0+i,flat+5*i)) return 0;
 return 1;
}
