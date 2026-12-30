/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#if !defined(PBAM_GUARD_EPOCH) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG 28/31-second guard epoch profile required
#endif
#include "GuardEpochNative.h"
#include "../../Sec/BoardLayout.h"
#include "../../Sec/DebugJournalDescriptor.h"
#include "../../Sec/NativeImageBoundConfig.h"
#include "../MemoryMapLib/NativeImageRun.h"
_Static_assert(PBAM_GUARD_EPOCH_WORD>=PBAM_IMAGE_HANDOFF_WORD+PBAM_IMAGE_HANDOFF_WORDS,"No handoff overlap");
_Static_assert(PBAM_GUARD_EPOCH_WORD+PBAM_GUARD_EPOCH_WORDS<=1024,"Owned page bound");
int PbamGuardEpochClockBeforeMmu(void *context,PbamEpochTick *value) {
 (void)context;unsigned long long el,daif,ctl,hz,cpu,sctlr;
 if(!value)return 0;
 __asm__ volatile("mrs %0,CurrentEL":"=r"(el));if(el!=4)return 0;
 __asm__ volatile("mrs %0,daif":"=r"(daif));
 __asm__ volatile("mrs %0,cntv_ctl_el0":"=r"(ctl));
 __asm__ volatile("mrs %0,cntfrq_el0":"=r"(hz));
 __asm__ volatile("mrs %0,mpidr_el1":"=r"(cpu));
 __asm__ volatile("mrs %0,sctlr_el1":"=r"(sctlr));
 if(daif!=0x3c0 || (ctl!=0 && ctl!=2) || hz!=PBAM_GUARD_EPOCH_HZ ||
    (cpu&0xff00ffffffULL) || (sctlr&5))return 0;
 __asm__ volatile("isb\n mrs %0,cntvct_el0":"=r"(*value)::"memory");return *value!=0;
}
#ifdef PBAM_DEBUG_GUARD
static int epoch_write(void *context,unsigned word,unsigned value) {
 (void)context;
 if(word<PBAM_GUARD_EPOCH_WORD || word>=PBAM_GUARD_EPOCH_WORD+PBAM_GUARD_EPOCH_WORDS)return 0;
 BoardStage(word,value);return 1;
}
static int epoch_barrier(void *context) {
 (void)context;__asm__ volatile("dsb sy":::"memory");return 1;
}
int PbamArmEpochDebugGuard(const void *dt,unsigned length,const GuardIo *guard) {
 const PbamImageBuild expected=PBAM_IMAGE_BUILD_EXPECTED;
 const volatile unsigned *log=(const volatile unsigned *)(unsigned long)BOARD_LOG;
 unsigned long long slot=0;
 PbamImageBinding binding={0};
 /* Caller has already validated and owns BOARD_LOG. Missing binding must not
  * suppress the guard: the common coordinator still calls it once. */
 if((Phys)dt<=0xffffffffULL && journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&slot) &&
    log[5]==0x41354731u && log[6]==expected.nonce && log[7]==~expected.nonce &&
    log[18]==(unsigned)(Phys)dt && log[19]==length) {
  binding=(PbamImageBinding){expected.nonce,(unsigned)(Phys)dt,length,(unsigned)slot,
   {expected.build[0],expected.build[1],expected.build[2],expected.build[3]},expected.shim_bytes};
 }
 return PbamArmGuardWithEpoch(dt,length,guard,&binding,PbamGuardEpochClockBeforeMmu,
  epoch_write,epoch_barrier,0);
}
#endif
int PbamConsumeGuardEpoch(unsigned long original,unsigned bytes,PbamGuardEpoch *out) {
 const PbamImageBuild expected=PBAM_IMAGE_BUILD_EXPECTED;
 const volatile unsigned *log=(const volatile unsigned *)(unsigned long)BOARD_LOG;
 unsigned long long slot=0;PbamImageBinding binding;PbamEpochTick now=0;
 if(!out)return 0;
 *out=(PbamGuardEpoch){0};
 if(!journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&slot) ||
    !PbamBindNativeImageRun(log,original,bytes,slot,0x41354631u,&expected,&binding) ||
    !PbamGuardEpochClockBeforeMmu(0,&now))return 0;
 return PbamReadGuardEpoch(log,1024,&binding,now,out);
}
