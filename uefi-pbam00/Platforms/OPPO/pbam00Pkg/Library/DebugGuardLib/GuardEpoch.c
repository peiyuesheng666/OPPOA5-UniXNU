/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "GuardEpoch.h"
static int binding_ok(const PbamImageBinding *b) {
 if(!b || !b->nonce || !b->dt || (b->dt&7) || b->dt_bytes<40 ||
    b->dt_bytes>0x200000 || (Phys)b->dt+b->dt_bytes>0x100000000ULL ||
    !b->slot || (b->slot&4095) || !b->shim_bytes || (b->shim_bytes&4095) ||
    b->shim_bytes>0x20000000u)return 0;
 for(unsigned i=0;i<4;i++)if(!b->build[i])return 0;
 return 1;
}
static void put64(unsigned *p,PbamEpochTick n){p[0]=(unsigned)n;p[1]=(unsigned)(n>>32);}
static PbamEpochTick get64(const unsigned *p){return p[0]|((PbamEpochTick)p[1]<<32);}
int PbamBuildGuardEpoch(const PbamImageBinding *b,PbamEpochTick before,
 PbamEpochTick after,unsigned out[PBAM_GUARD_EPOCH_WORDS]) {
 if(!out)return 0;
 for(unsigned i=0;i<PBAM_GUARD_EPOCH_WORDS;i++)out[i]=0;
 if(!binding_ok(b) || !before || before>~0ULL-PBAM_GUARD_EPOCH_TICKS ||
    after<before || after>=before+PBAM_GUARD_EPOCH_TICKS)return 0;
 unsigned w[PBAM_GUARD_EPOCH_WORDS]={PBAM_GUARD_EPOCH_MAGIC,~PBAM_GUARD_EPOCH_MAGIC,
  1,PBAM_GUARD_EPOCH_WORDS,b->nonce,~b->nonce,b->dt,b->dt_bytes,b->slot,
  b->build[0],b->build[1],b->build[2],b->build[3],b->shim_bytes,28,31,
  (unsigned)PBAM_GUARD_EPOCH_HZ,1}; /* counter kind1 = CNTVCT_EL0 */
 PbamEpochTick stop=before+PBAM_GUARD_EPOCH_TICKS;
 put64(w+18,before);put64(w+20,after);put64(w+22,stop);
 put64(w+24,~before);put64(w+26,~after);put64(w+28,~stop);
 w[30]=0x3c0;w[31]=0; /* masked DAIF; no enabled virtual timer */
 w[32]=28u*32765u;w[33]=31u*32765u; /* existing nominal guard constants */
 for(unsigned i=0;i<PBAM_GUARD_EPOCH_WORDS;i++)out[i]=w[i];
 return 1;
}
int PbamReadGuardEpoch(const volatile unsigned *log,unsigned words,
 const PbamImageBinding *expected,PbamEpochTick now,PbamGuardEpoch *out) {
 if(!out)return 0;
 *out=(PbamGuardEpoch){0};
 if(!log || words<PBAM_GUARD_EPOCH_WORD+PBAM_GUARD_EPOCH_WORDS || !now)return 0;
 unsigned w[PBAM_GUARD_EPOCH_WORDS],canonical[PBAM_GUARD_EPOCH_WORDS];
 for(unsigned i=0;i<PBAM_GUARD_EPOCH_WORDS;i++)w[i]=log[PBAM_GUARD_EPOCH_WORD+i];
 for(unsigned i=0;i<PBAM_GUARD_EPOCH_WORDS;i++)if(w[i]!=log[PBAM_GUARD_EPOCH_WORD+i])return 0;
 PbamEpochTick before=get64(w+18),after=get64(w+20);
 if(!PbamBuildGuardEpoch(expected,before,after,canonical))return 0;
 for(unsigned i=0;i<PBAM_GUARD_EPOCH_WORDS;i++)if(w[i]!=canonical[i])return 0;
 PbamEpochTick deadline=get64(w+22);
 if(now<after || now>=deadline)return 0;
 *out=(PbamGuardEpoch){before,after,deadline};return 1;
}
#ifdef PBAM_DEBUG_GUARD
#if !defined(PBAM_GUARD_EPOCH) || !defined(PBAM_NATIVE32_EXTENDED_GUARD)
#error Guard epoch only supports the explicit existing 28/31-second DEBUG profile
#endif
int PbamArmGuardWithEpoch(const void *dt,unsigned length,const GuardIo *guard,
 const PbamImageBinding *binding,PbamEpochClock clock,PbamEpochWrite write,
 PbamEpochBarrier barrier,void *context) {
 PbamEpochTick before=0,after=0;
 int cleared=write && barrier && write(context,PBAM_GUARD_EPOCH_WORD,0) && barrier(context);
 int sampled=cleared && clock && clock(context,&before);
 /* This is the one existing watchdog implementation. Its MMIO/reset order,
  * failure behavior and final initial RESET write are not changed. */
 int armed=PbamArmDebugGuard(dt,length,guard);
 if(!armed || !sampled || !clock(context,&after))return 0;
 unsigned w[PBAM_GUARD_EPOCH_WORDS];
 if(!PbamBuildGuardEpoch(binding,before,after,w))return 0;
 for(unsigned i=1;i<PBAM_GUARD_EPOCH_WORDS;i++)
  if(!write(context,PBAM_GUARD_EPOCH_WORD+i,w[i]))return 0;
 if(!barrier(context) || !write(context,PBAM_GUARD_EPOCH_WORD,w[0]) || !barrier(context))return 0;
 return 1;
}
#endif
