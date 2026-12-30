/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#if !defined(PBAM_NATIVE_PERIODIC_TIMER) || defined(MDEPKG_NDEBUG)
#error Explicit native periodic timer DEBUG profile only
#endif
#include "Ppi20TimerArch.h"
static int context(void){
 uint64_t el,mpidr,hz;
 __asm__ volatile("mrs %0,CurrentEL":"=r"(el));
 if(el!=4)return -1;
 __asm__ volatile("mrs %0,mpidr_el1":"=r"(mpidr));
 __asm__ volatile("mrs %0,cntfrq_el0":"=r"(hz));
 return (mpidr&0xff00ffffffULL) || hz!=19200000?-1:0;
}
int PbamTimerArchNativeMask(void *opaque,uint64_t *saved){
 (void)opaque;if(!saved || context())return -1;
 uint64_t daif;__asm__ volatile("mrs %0,daif":"=r"(daif)::"memory");
 /* Pinned Mu ArmEnableInterrupts clears BOTH I and F (#3). Preserve the
  * caller's exact I/F pair, while enforcing D/A masked and service I/F masked. */
 if((daif&~0xc0ULL)!=0x300)return -1;
 __asm__ volatile("msr daifset,#3\n isb":::"memory");
 *saved=daif;return 0;
}
int PbamTimerArchNativeRestore(void *opaque,uint64_t saved){
 (void)opaque;if((saved&~0xc0ULL)!=0x300 || context())return -1;
 uint64_t daif;__asm__ volatile("mrs %0,daif":"=r"(daif)::"memory");
 if(daif!=0x3c0)return -1;
 __asm__ volatile("msr daif,%0\n isb"::"r"(saved):"memory");
 return 0;
}
