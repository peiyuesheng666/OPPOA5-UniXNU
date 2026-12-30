#pragma once
#ifndef PBAM_MDP_CONTEXT_JOURNAL
#error Explicit selected-context diagnostic profile required
#endif
#include "MdpSmmuJournal.h"
#define PBAM_CONTEXT_HEADER 0x41354348u
#define PBAM_CONTEXT_ROW0 0x41354360u
static int PbamMdpContextPublish(volatile unsigned *slot,unsigned capacity,const unsigned *trace,
                                const PbamMdpContextSample *s) {
 if (!s || s->route_completed>1 || s->selected>1 || s->valid>4095 ||
     s->stable>4095 || s->recheck_complete>1) return 0;
 if (!PbamSmmuPublish(slot,capacity,trace,&s->route,s->route_completed)) return 0;
 unsigned header[5]={s->route_completed,s->selected,s->valid,s->stable,s->recheck_complete};
 if (!PbamSmmuLine(slot,capacity,trace,PBAM_CONTEXT_HEADER,header)) return 0;
 unsigned flat[15]={0};
 for (unsigned i=0;i<12;i++) flat[i]=s->words[i];
 for (unsigned i=0;i<3;i++)
  if (!PbamSmmuLine(slot,capacity,trace,PBAM_CONTEXT_ROW0+i,flat+5*i)) return 0;
 return 1;
}
