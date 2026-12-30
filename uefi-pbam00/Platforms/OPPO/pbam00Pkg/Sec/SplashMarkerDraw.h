#pragma once
#include "SplashHandoff.h"
/* Write-only monochrome U glyph in the SAME32x32 footprint as the early marker.
 * No pixel reader, direct pointer, MMIO configuration or mapping authorization.
 * Physical caller must check current EL/MMU and each page's permissions/type. */
typedef int (*PbamSplashWriteByte)(void *,unsigned long long,unsigned char);
typedef int (*PbamSplashWriteBarrier)(void *);
static inline int PbamSplashGlyph(const PbamSplashPlan *p,PbamSplashWriteByte write,
 PbamSplashWriteBarrier barrier,void *ctx,unsigned *written) {
 if(!written)return 0;
 *written=0;
 if(!p || !write || !barrier || p->base!=PBAM_SPLASH_BASE || p->mapped_bytes!=PBAM_SPLASH_MAP_BYTES ||
    p->bytes!=PBAM_SPLASH_BYTES || p->stride!=PBAM_SPLASH_STRIDE || p->width!=720 || p->height!=1520)return 0;
 for(unsigned y=16;y<48;y++)for(unsigned x=16;x<48;x++) {
  unsigned char value=((x>=19 && x<24 && y<43) || (x>=40 && x<45 && y<43) ||
                       (x>=19 && x<45 && y>=40 && y<45))?255:0;
  for(unsigned c=0;c<3;c++) {
   unsigned long long a=p->base+(unsigned long long)y*p->stride+x*3+c;
   if(!write(ctx,a,value))return 0;
   ++*written;
  }
 }
 return barrier(ctx);
}
