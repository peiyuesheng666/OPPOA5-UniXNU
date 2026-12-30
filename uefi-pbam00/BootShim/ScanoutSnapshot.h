#pragma once
/* Diagnostic callback selector only. NO register writes, pixel reads, clock,
 * SMMU, DSI, interrupt/counter enables or retries. Caller must first pass fresh
 * FDT/MDSS/guard/CPU gates. Raw counters may be disabled; no scanout inference. */
#define PBAM_SCANOUT_SNAPSHOT_COMMIT 0x41355653u
typedef int (*PbamScanoutRead32)(void *,unsigned long long,unsigned *);
typedef struct { unsigned unpack,current_source,ctl_flush,line_before,line_after,valid; } PbamScanoutSample;
static inline int PbamScanoutReadAddress(unsigned long long a) {
 return a==0x1a15034ULL || a==0x1a150a4ULL || a==0x1a02018ULL || a==0x1a6b8b0ULL;
}
__attribute__((noinline)) static int PbamScanoutBegin(PbamScanoutRead32 rd,void *ctx,PbamScanoutSample *s) {
 if(!s)return 0;
 *s=(PbamScanoutSample){0};
 if(!rd || !rd(ctx,0x1a15034ULL,&s->unpack))return 0;
 s->valid=1;
 if(!rd(ctx,0x1a150a4ULL,&s->current_source))return 0;
 s->valid|=2;
 if(!rd(ctx,0x1a02018ULL,&s->ctl_flush))return 0;
 s->valid|=4;
 if(!rd(ctx,0x1a6b8b0ULL,&s->line_before))return 0;
 s->valid|=8;
 return 1;
}
__attribute__((noinline)) static int PbamScanoutEnd(PbamScanoutRead32 rd,void *ctx,PbamScanoutSample *s) {
 if(!s || s->valid!=15 || !rd)return 0;
 if(!rd(ctx,0x1a6b8b0ULL,&s->line_after))return 0;
 s->valid|=16;
 return 1;
}
