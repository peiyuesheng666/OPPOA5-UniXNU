#pragma once
/* Native BGRX32 in-place handover core. This header has NO physical pointers or
 * access backend. Explicit guarded native32 debug profile ONLY. Caller must arm
 * the one-shot Recovery guard, own an empty journal and acquire fresh same-boot
 * display/context/CPU/scanout samples. These checks are not authentication.
 * No pixel/register readback, clock/panel/SMMU changes, retries or rollback.
 * A failed/partial transition is terminal until the independent guard resets.
 */
#include "GuardedSplashMarker.h"
#include "ScanoutSnapshot.h"
#include "../Platforms/OPPO/pbam00Pkg/Sec/NativeScanout32Layout.h"
typedef struct { unsigned long long base,size; } PbamNative32Span;
typedef struct { unsigned long long base;unsigned bytes,mapped_bytes,stride,width,height,refusal_reason; } PbamNative32Plan;
static int PbamNative32PlanValid(const PbamNative32Plan *p) {
 return p && p->base==PBAM_NATIVE32_BASE && p->bytes==PBAM_NATIVE32_BYTES &&
  p->mapped_bytes==PBAM_NATIVE32_MAP_BYTES && p->stride==PBAM_NATIVE32_STRIDE &&
  p->width==720 && p->height==1520 && !p->refusal_reason;
}
static int PbamNative32Disjoint(PbamNative32Span s) {
 return s.size && s.base+s.size>s.base &&
  (s.base+s.size<=PBAM_NATIVE32_BASE || s.base>=PBAM_NATIVE32_BASE+PBAM_NATIVE32_MAP_BYTES);
}
/* Exactly four mandatory live exclusions: executing shim+stack, SEC/FV arena,
 * journal page, and original physical DT. Do not pass a host pointer as DT PA.
 * FDT fixed owners/reservation-map/DDR checks cover the ENTIRE enlarged span. */
/* Failure codes are diagnostics, not permission or exception recovery.
 * Failed output always has base/geometry zero. No gate is weakened. */
enum {
 PBAM_N32_CAPTURE=1,PBAM_N32_CAPTURE_CPU=2,PBAM_N32_SCAN_VALID=3,
 PBAM_N32_UNPACK=4,PBAM_N32_SOURCE=5,PBAM_N32_FLUSH=6,
 PBAM_N32_ELIGIBLE=7,PBAM_N32_OLD_PLAN=8,PBAM_N32_OWNER=9,
 PBAM_N32_SPAN0=10,PBAM_N32_SPAN1=11,PBAM_N32_SPAN2=12,PBAM_N32_SPAN3=13,
 PBAM_N32_JOURNAL=14,PBAM_N32_DT_ADDRESS=15,PBAM_N32_DT_LENGTH=16,
 PBAM_N32_DT_END=17,PBAM_N32_CPU_SAMPLE=31,PBAM_N32_PROGRESS_FAILED=32
};
#define PBAM_NATIVE32_GATE_FAILURE 0x41354e46u
#define PBAM_NATIVE32_GATE_CONTEXT 0x41354e43u
/* Six append-only checkpoints are emitted by the production caller/core.
 * Observer failure is terminal and leaves a zero plan, never weakens gates. */
typedef int (*PbamNative32Progress)(void *,unsigned);
__attribute__((noinline)) static int PbamNative32Prepare(const void *dt,unsigned length,
 const PbamMarkerCapture *capture,const PbamScanoutSample *scanout,
 unsigned current_el,unsigned long long sctlr,
 const PbamNative32Span owners[4],PbamNative32Plan *out,
 PbamNative32Progress progress,void *progress_context) {
 if(!out)return 0;
 *out=(PbamNative32Plan){0};
#define N32_REFUSE(code) do {out->refusal_reason=(code);return 0;} while(0)
#define N32_PROGRESS(step) do {if(progress && !progress(progress_context,(step)))N32_REFUSE(PBAM_N32_PROGRESS_FAILED);} while(0)
 if(!capture || !scanout || !owners)N32_REFUSE(PBAM_N32_CAPTURE);
 if(capture->cpu_valid!=3 || capture->el_before!=4 || capture->el_after!=4 ||
  (capture->sctlr_before&5) || (capture->sctlr_after&5))N32_REFUSE(PBAM_N32_CAPTURE_CPU);
 if(scanout->valid!=31)N32_REFUSE(PBAM_N32_SCAN_VALID);
 if(scanout->unpack!=0x00020001u)N32_REFUSE(PBAM_N32_UNPACK);
 if(scanout->current_source!=PBAM_NATIVE32_BASE)N32_REFUSE(PBAM_N32_SOURCE);
 if(scanout->ctl_flush!=0)N32_REFUSE(PBAM_N32_FLUSH);
 N32_PROGRESS(3); /* simple capture/CPU/scanout checks passed; fresh FDT follows */
 PbamMarkerPlan current;
 unsigned owner_refused=0;
 if(!PbamMarkerEligibleRange(dt,length,&capture->display,&capture->context,current_el,sctlr,&current,
     PBAM_NATIVE32_MAP_BYTES,&owner_refused))
  N32_REFUSE(owner_refused?PBAM_N32_OWNER:PBAM_N32_ELIGIBLE);
 N32_PROGRESS(4); /* fresh full eligibility + expanded owner returned success */
 if(capture->plan.base!=current.base || capture->plan.bytes!=current.bytes ||
  capture->plan.stride!=current.stride)N32_REFUSE(PBAM_N32_OLD_PLAN);
 N32_PROGRESS(5); /* prior-plan equality passed; expanded owner already fresh above */
 for(unsigned i=0;i<4;i++)if(!PbamNative32Disjoint(owners[i]))N32_REFUSE(PBAM_N32_SPAN0+i);
 if(owners[2].size!=4096 || (owners[2].base&4095))N32_REFUSE(PBAM_N32_JOURNAL);
 if(!owners[3].base || owners[3].base>0xffffffffULL || (owners[3].base&7))N32_REFUSE(PBAM_N32_DT_ADDRESS);
 if(owners[3].size!=length)N32_REFUSE(PBAM_N32_DT_LENGTH);
 if(owners[3].base+length>0x100000000ULL)N32_REFUSE(PBAM_N32_DT_END);
 N32_PROGRESS(6); /* all four live exclusions + original DT geometry passed */
 *out=(PbamNative32Plan){PBAM_NATIVE32_BASE,PBAM_NATIVE32_BYTES,PBAM_NATIVE32_MAP_BYTES,
  PBAM_NATIVE32_STRIDE,720,1520,0};return 1;
#undef N32_PROGRESS
#undef N32_REFUSE
}
static int PbamNative32PixelAddress(unsigned long long a) {
 return a>=PBAM_NATIVE32_BASE && a<PBAM_NATIVE32_BASE+PBAM_NATIVE32_BYTES && !(a&3);
}
/* Three unmistakable color strips plus large centered white U on black.
 * Integer 0x00RRGGBB is B,G,R,X in little-endian memory. Entire frame is
 * initialized BEFORE changing source format; source address/timings unchanged. */
static unsigned PbamNative32Pixel(unsigned x,unsigned y) {
 if(x>=720 || y>=1520)return 0;
 if(y>=96 && y<192)return x<240?0x00ff0000u:x<480?0x0000ff00u:0x000000ffu;
 if(y>=568 && y<888 && ((x>=224 && x<264 && y<848) ||
   (x>=456 && x<496 && y<848) || (x>=224 && x<496 && y>=808)))return 0x00ffffffu;
 return 0;
}
static int PbamNative32RegisterPair(unsigned long long a,unsigned v) {
 return (a==0x1a15024ULL && v==PBAM_NATIVE32_STRIDE) ||
  (a==0x1a15030ULL && v==PBAM_NATIVE32_FORMAT) ||
  (a==0x1a15034ULL && v==PBAM_NATIVE32_UNPACK) ||
  (a==0x1a02018ULL && v==8);
}
typedef int (*PbamNative32Write)(void *,unsigned long long,unsigned);
typedef int (*PbamNative32Barrier)(void *);
typedef struct {
 unsigned pixel_words_written,register_writes_attempted,register_writes_returned;
 unsigned framebuffer_barrier_returned,config_barrier_returned,flush_barrier_returned;
} PbamNative32Result;
/* Result reports ONLY callback completion, NEVER register/pixel verification,
 * latch/scanout/GOP/XNU success. No completion after an ambiguous callback. */
__attribute__((noinline)) static int PbamNative32Transition(const PbamNative32Plan *plan,
 PbamNative32Write pixel,PbamNative32Write reg,PbamNative32Barrier barrier,
 void *ctx,PbamNative32Result *result) {
 if(!result)return 0;
 *result=(PbamNative32Result){0};
 if(!PbamNative32PlanValid(plan) || !pixel || !reg || !barrier)return 0;
 for(unsigned y=0;y<1520;y++)for(unsigned x=0;x<720;x++) {
  unsigned long long a=plan->base+(unsigned long long)y*plan->stride+x*4;
  if(!PbamNative32PixelAddress(a) || !pixel(ctx,a,PbamNative32Pixel(x,y)))return 0;
  result->pixel_words_written++;
 }
 if(!barrier(ctx))return 0;
 result->framebuffer_barrier_returned=1;
 static const unsigned long long addresses[]={0x1a15024,0x1a15030,0x1a15034,0x1a02018};
 static const unsigned values[]={PBAM_NATIVE32_STRIDE,PBAM_NATIVE32_FORMAT,PBAM_NATIVE32_UNPACK,8};
 for(unsigned i=0;i<4;i++) {
  if(i==3) {
   if(!barrier(ctx))return 0;
   result->config_barrier_returned=1;
  }
  if(!PbamNative32RegisterPair(addresses[i],values[i]))return 0;
  result->register_writes_attempted++;
  if(!reg(ctx,addresses[i],values[i]))return 0;
  result->register_writes_returned++;
 }
 if(!barrier(ctx))return 0;
 result->flush_barrier_returned=1;return 1;
}
