#pragma once
/* Diagnostic serialization only; no MMIO/framebuffer access.
 * Include after ReadOnlyDisplay.h and DebugPstoreJournal.h.
 * Caller still needs an archived, owned, empty slot and a recovery guard. */
#ifndef PBAM_DISPLAY_JOURNAL
#error Explicit display journal profile required
#endif
#define PBAM_DISPLAY_INTENT 0x41354449u
#define PBAM_DISPLAY_HEADER 0x41354448u
#define PBAM_DISPLAY_ROW0 0x41354460u
static int PbamDisplayLine(volatile unsigned *slot,unsigned capacity,
                          const unsigned *trace,unsigned code,const unsigned data[5]) {
 if (!trace || !data) return 0;
 unsigned words[8];
 for (unsigned i=0;i<5;i++) words[i]=data[i];
 words[5]=code;words[6]=trace[6];words[7]=trace[7];
 return journal_append(slot,capacity,(const volatile unsigned char *)words);
}
static inline int PbamDisplayIntent(volatile unsigned *slot,unsigned capacity,const unsigned *trace) {
 const unsigned zero[5]={0};
 return PbamDisplayLine(slot,capacity,trace,PBAM_DISPLAY_INTENT,zero);
}
static int PbamDisplayPublish(volatile unsigned *slot,unsigned capacity,const unsigned *trace,
                              const PbamDisplaySample *s,unsigned completed) {
 if (!s || completed>1 || (s->global_valid&~3u) ||
     (s->control_valid&~7u) || (s->pipe_valid&~15u)) return 0;
 unsigned header[5]={s->global_valid|(completed<<31),s->control_valid,s->pipe_valid,
                     s->intf_select,s->timing_enable};
 if (!PbamDisplayLine(slot,capacity,trace,PBAM_DISPLAY_HEADER,header)) return 0;
 // Flatten explicitly, without type-punning the struct or assuming padding.
 unsigned flat[45],pos=0;
 for (unsigned c=0;c<3;c++) for (unsigned j=0;j<3;j++) flat[pos++]=s->control[c][j];
 for (unsigned p=0;p<4;p++) for (unsigned j=0;j<9;j++) flat[pos++]=s->pipe[p][j];
 for (unsigned row=0;row<9;row++)
  if (!PbamDisplayLine(slot,capacity,trace,PBAM_DISPLAY_ROW0+row,flat+row*5)) return 0;
 return 1;
}
