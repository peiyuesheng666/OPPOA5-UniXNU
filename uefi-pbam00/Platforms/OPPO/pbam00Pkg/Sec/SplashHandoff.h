#pragma once
/* Run-bound metadata, NOT authentication or an independent ownership grant.
 * Producer MUST have passed both fresh marker snapshots, full FDT/DDR/owner
 * checks, disjoint exclusions and guarded byte writes in THIS boot. Consumer
 * only accepts the same nonce/DT binding. No MMIO, pixel reads or writes here. */
#define PBAM_SPLASH_LOG_WORD 32u
#define PBAM_SPLASH_WORDS 16u
#define PBAM_SPLASH_MAGIC 0x41354642u
#define PBAM_SPLASH_BASE 0x90001000ULL
#ifdef PBAM_NATIVE_SCANOUT32
#include "NativeScanout32Layout.h"
#define PBAM_SPLASH_BYTES PBAM_NATIVE32_BYTES
#define PBAM_SPLASH_MAP_BYTES PBAM_NATIVE32_MAP_BYTES
#define PBAM_SPLASH_STRIDE PBAM_NATIVE32_STRIDE
#define PBAM_SPLASH_VERSION 2u
#define PBAM_SPLASH_FORMAT PBAM_NATIVE32_FORMAT
#else
#define PBAM_SPLASH_BYTES 3283200u
#define PBAM_SPLASH_MAP_BYTES 0x322000u
#define PBAM_SPLASH_STRIDE 2160u
#define PBAM_SPLASH_VERSION 1u
#define PBAM_SPLASH_FORMAT 0x2243fu
#endif
typedef struct {
 unsigned long long base,mapped_bytes;
 unsigned bytes,stride,width,height;
} PbamSplashPlan;
static inline int PbamSplashBuild(unsigned nonce,unsigned dt,unsigned length,unsigned out[PBAM_SPLASH_WORDS]) {
 if (!out || !nonce || !dt || (dt&7) || length<40 || length>0x200000 ||
     (unsigned long long)dt+length>0x100000000ULL ||
     !((unsigned long long)dt+length<=PBAM_SPLASH_BASE ||
       (unsigned long long)dt>=PBAM_SPLASH_BASE+PBAM_SPLASH_MAP_BYTES)) return 0;
 const unsigned words[PBAM_SPLASH_WORDS]={PBAM_SPLASH_MAGIC,~PBAM_SPLASH_MAGIC,PBAM_SPLASH_VERSION,
  (unsigned)PBAM_SPLASH_BASE,PBAM_SPLASH_BYTES,PBAM_SPLASH_STRIDE,720,1520,
  PBAM_SPLASH_FORMAT,dt,length,nonce,~nonce,PBAM_SPLASH_MAP_BYTES,0,0};
 for(unsigned i=0;i<PBAM_SPLASH_WORDS;i++)out[i]=words[i];
 return 1;
}
static inline int PbamSplashRead(const volatile unsigned *log,unsigned count,unsigned dt,unsigned length,PbamSplashPlan *out) {
 if (!out) return 0;
 *out=(PbamSplashPlan){0};
 if (!log || count<PBAM_SPLASH_LOG_WORD+PBAM_SPLASH_WORDS ||
     log[5]!=0x41354631 || !log[6] || log[7]!=~log[6] ||
     log[18]!=dt || log[19]!=length || log[20]!=~dt || log[21]!=~length) return 0;
 unsigned nonce=log[6],expected[PBAM_SPLASH_WORDS],first[PBAM_SPLASH_WORDS];
 if (!PbamSplashBuild(nonce,dt,length,expected))return 0;
 for(unsigned i=0;i<PBAM_SPLASH_WORDS;i++) {
  first[i]=log[PBAM_SPLASH_LOG_WORD+i];if(first[i]!=expected[i])return 0;
 }
 for(unsigned i=0;i<PBAM_SPLASH_WORDS;i++)if(log[PBAM_SPLASH_LOG_WORD+i]!=first[i])return 0;
 if(log[6]!=nonce || log[7]!=~nonce || log[5]!=0x41354631)return 0;
 out->base=PBAM_SPLASH_BASE;out->mapped_bytes=PBAM_SPLASH_MAP_BYTES;
 out->bytes=PBAM_SPLASH_BYTES;out->stride=PBAM_SPLASH_STRIDE;out->width=720;out->height=1520;
 return 1;
}
