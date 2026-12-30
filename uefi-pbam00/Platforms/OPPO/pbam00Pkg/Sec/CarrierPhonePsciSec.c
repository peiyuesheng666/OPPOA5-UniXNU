/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * DEBUG, read-only standard PSCI queries on declared PBAM00 SMC interface.
 * Terminal before DXE; no CPU_ON/OFF or RAM/guard/peripheral changes. */
#if !defined(PBAM_PHONE_PSCI_OBSERVATION) || !defined(PBAM_CARRIER_CPU_ROOTS) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG fresh-context phone PSCI query required
#endif
#include <PiPei.h>
#include <Library/BaseMemoryLib.h>
#include <libfdt.h>
#include <string.h>
#include "CarrierFreshContextSec.h"
#include "../Tests/CarrierPhoneLoaderDxe/PhoneLoaderJournal.h"
#include "../../../../BootShim/ReadOnlyPsci.h"
__attribute__((noreturn)) VOID PbamCarrierFreshContextRefuse(EFI_STATUS Status);
STATIC int Continue(void *ctx) {
 return !EFI_ERROR(PbamCarrierNativeContinue(&((PbamFreshCarrierContext *)ctx)->Native));
}
__attribute__((noinline)) STATIC int Query(void *ctx,unsigned fid,unsigned a,unsigned b,unsigned *value) {
 (VOID)ctx;
 if(!value || b || !((fid==PBAM_PSCI_VERSION && !a) ||
  (fid==PBAM_PSCI_FEATURES && a==PBAM_PSCI_AFFINITY64) ||
  (fid==PBAM_PSCI_AFFINITY64 && (a<=3 || (a>=0x100 && a<=0x103)))))return 0;
 register UINT64 x0 __asm__("x0")=fid;
 register UINT64 x1 __asm__("x1")=a;
 register UINT64 x2 __asm__("x2")=b;
 register UINT64 x3 __asm__("x3")=0;
 __asm__ volatile("dsb sy\n smc #0\n isb":"+r"(x0),"+r"(x1),"+r"(x2),"+r"(x3)::
  "x4","x5","x6","x7","x8","x9","x10","x11","x12","x13","x14","x15","x16","x17","memory","cc");
 *value=(unsigned)x0; /* PSCI status/version is 32 bits, even with SMC64. */
 return 1;
}
__attribute__((noinline,noreturn)) VOID PbamObservePhonePsci(PbamFreshCarrierContext *c) {
 UINT64 el,raw;__asm__ volatile("mrs %0,CurrentEL\n mrs %1,mpidr_el1":"=r"(el),"=r"(raw));
 UINT64 affinity=raw&0xff00ffffffULL;
 BOOLEAN selected=el==4 && Continue(c) && PbamPsciSelect((VOID *)(UINTN)c->ResourceFdt,(unsigned)c->FdtBytes);
 PhoneLoaderEvent(60,selected?EFI_SUCCESS:EFI_ACCESS_DENIED,(UINTN)el);
 PhoneLoaderEvent(61,(EFI_STATUS)raw,(UINTN)affinity);
 if(!selected)PbamCarrierFreshContextRefuse(EFI_ACCESS_DENIED);
 /* Phase60 is durable before first SMC. All following values are raw, not EFI_STATUS. */
 PbamPsciSample s;
 int result=PbamPsciObserve((VOID *)(UINTN)c->ResourceFdt,(unsigned)c->FdtBytes,affinity,Query,Continue,c,&s);
 PhoneLoaderEvent(62,(EFI_STATUS)s.version,PBAM_PSCI_VERSION);
 PhoneLoaderEvent(63,(EFI_STATUS)s.features,PBAM_PSCI_AFFINITY64);
 for(UINTN i=0;i<8;i++)PhoneLoaderEvent(64+i,(EFI_STATUS)((UINT64)s.state[0][i]|((UINT64)s.state[1][i]<<32)),PbamPsciMpidrs[i]);
 PhoneLoaderEvent(72,(EFI_STATUS)(UINT64)(INT64)result,s.calls|(s.mask<<5)|(s.stopped<<23));
 PhoneLoaderEvent(73,EFI_ABORTED,0); /* intentional stop, no loader/XNU */
 for(;;)__asm__ volatile("wfe":::"memory");
}
