#pragma once
#ifndef PBAM_SPLASH_MARKER_JOURNAL
#error Explicit guarded marker journal profile required
#endif
#include "DisplayJournal.h"
#include "MdpContextJournal.h"
#define PBAM_MARKER_READ_INTENT 0x41354d49u
#define PBAM_MARKER_META 0x41354d48u
#define PBAM_MARKER_CPU0 0x41354d60u
#define PBAM_MARKER_PLAN 0x41354d50u
#define PBAM_MARKER_WRITE_INTENT 0x41354d57u
#define PBAM_MARKER_RESULT 0x41354d53u /* write-only v1; legacy readback used 0x41354d52 */
/* Append-only evidence. No device reads/writes or implicit permission. */
__attribute__((noinline)) static int PbamMarkerJournalIntent(volatile unsigned *slot,unsigned cap,const unsigned *trace) {
 const unsigned zero[5]={0};
 return PbamDisplayLine(slot,cap,trace,PBAM_MARKER_READ_INTENT,zero);
}
__attribute__((noinline)) static int PbamMarkerJournalCapture(volatile unsigned *slot,unsigned cap,const unsigned *trace,
 const PbamMarkerCapture *s,unsigned completed) {
 if (s) {
  const unsigned entry[5]={11,completed,s->cpu_valid,s->el_before,s->el_after};
  if (!PbamDisplayLine(slot,cap,trace,0x41354d7au,entry)) return 0;
 }
 if (!s || completed>1 || (s->cpu_valid!=0 && s->cpu_valid!=1 && s->cpu_valid!=3)) return 0;
 if (completed && (s->cpu_valid!=3 || s->el_before!=4 || s->el_after!=4 ||
     ((s->sctlr_before|s->sctlr_after)&5) || s->plan.base!=0x90001000ULL ||
     s->plan.stride!=2160 || s->plan.bytes!=3283200)) return 0;
 unsigned meta[5]={completed,s->cpu_valid,0,0,0};
 unsigned cpu0[5]={s->el_before,(unsigned)s->sctlr_before,(unsigned)(s->sctlr_before>>32),0,0};
 unsigned cpu1[5]={s->el_after,(unsigned)s->sctlr_after,(unsigned)(s->sctlr_after>>32),0,0};
 unsigned plan[5]={(unsigned)s->plan.base,(unsigned)(s->plan.base>>32),s->plan.stride,s->plan.bytes,0};
 unsigned display_complete=s->display.global_valid==3 && s->display.control_valid==7 && s->display.pipe_valid==15;
 return PbamDisplayPublish(slot,cap,trace,&s->display,display_complete) &&
        PbamMdpContextPublish(slot,cap,trace,&s->context) &&
        PbamDisplayLine(slot,cap,trace,PBAM_MARKER_META,meta) &&
        PbamDisplayLine(slot,cap,trace,PBAM_MARKER_CPU0,cpu0) &&
        PbamDisplayLine(slot,cap,trace,PBAM_MARKER_CPU0+1,cpu1) &&
        PbamDisplayLine(slot,cap,trace,PBAM_MARKER_PLAN,plan);
}
__attribute__((noinline)) static int PbamMarkerJournalWriteIntent(volatile unsigned *slot,unsigned cap,const unsigned *trace) {
 const unsigned data[5]={0x90001000,2160,16,48,3072};
 return PbamDisplayLine(slot,cap,trace,PBAM_MARKER_WRITE_INTENT,data);
}
__attribute__((noinline)) static int PbamMarkerJournalResult(volatile unsigned *slot,unsigned cap,const unsigned *trace,
 unsigned completed,unsigned written) {
 if (completed>1 || written>3072 || (completed && written!=3072)) return 0;
 const unsigned data[5]={completed,written,0,0,0};
 return PbamDisplayLine(slot,cap,trace,PBAM_MARKER_RESULT,data);
}

/* One line after each successful acquisition boundary. It does not re-read
 * hardware, alter the journal extent, or overwrite a previously published line. */
typedef struct { volatile unsigned *slot;const unsigned *trace;const PbamMarkerCapture *capture; } PbamMarkerProgressContext;
__attribute__((noinline)) static int PbamMarkerJournalProgress(void *ctx,unsigned step) {
 const PbamMarkerProgressContext *p=ctx;
 if (!p || step<1 || step>10 || (step==10 && !p->capture)) return 0;
#ifdef PBAM_NATIVE_SCANOUT32
 /* All ten acquisition callbacks/gates still execute. Serialize only final
  * eligibility; two previously used rows now locate SEC HOB progress.
  * Keep the same append-only 50-row/4K journal; no validation is cached. */
 if(step!=10)return 1;
#endif
 unsigned data[5]={step,0,0,0,0};
 if (step==10) {
  data[1]=p->capture->plan.base!=0;data[2]=p->capture->el_after;
  data[3]=(unsigned)p->capture->sctlr_after;data[4]=(unsigned)(p->capture->sctlr_after>>32);
 }
 return PbamDisplayLine(p->slot,4096,p->trace,0x41354d70u+step-1,data);
}
