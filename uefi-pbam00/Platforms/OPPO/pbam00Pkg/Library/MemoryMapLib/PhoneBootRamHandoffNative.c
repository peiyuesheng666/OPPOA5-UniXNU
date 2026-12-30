/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#if !defined(PBAM_PHONE_BOOT_RAM_EXPERIMENT) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG phone RAM experiment required
#endif
#include <Uefi.h>
#include <Library/BaseMemoryLib.h>
#include "PhoneBootRamHandoff.h"
#include "../../Sec/BoardLayout.h"
#include "../../Sec/NativeImageBoundConfig.h"
#include "../../Library/MemoryMapLib/NativeImageRun.h"
#include "../../Library/MemoryMapLib/CarrierImageHandoff.h"
STATIC UINT64 Last;
EFI_STATUS PbamPhoneRamHandoffReady(CONST PbamPhoneRamHandoff *h){
 if(!h)return EFI_INVALID_PARAMETER;
 UINT64 el,hz,cpu,now,par;
 __asm__ volatile("mrs %0,CurrentEL":"=r"(el));if(el!=4)return EFI_UNSUPPORTED;
 __asm__ volatile("mrs %0,cntfrq_el0":"=r"(hz));
 __asm__ volatile("mrs %0,mpidr_el1":"=r"(cpu));
 if(hz!=PBAM_GUARD_EPOCH_HZ || (cpu&0xff00ffffffULL))return EFI_UNSUPPORTED;
 /* The log is the pre-existing owned, device-mapped board page. Inspect
  * translation before dereference, never map it or change guard registers.
  */
 __asm__ volatile("at s1e1r,%1\n isb\n mrs %0,par_el1":"=r"(par):"r"((UINT64)BOARD_LOG):"memory");
 if((par&1) || (par&0x0000fffffffff000ULL)!=BOARD_LOG || (par>>56))return EFI_ACCESS_DENIED;
 __asm__ volatile("isb\n mrs %0,cntvct_el0":"=r"(now)::"memory");
 if(now<h->PreparedAt || now<Last || now>=h->Epoch.Deadline)return EFI_TIMEOUT;
 CONST volatile unsigned *log=(VOID *)(UINTN)BOARD_LOG;
 CONST PbamImageBuild expected=PBAM_IMAGE_BUILD_EXPECTED;
 PbamImageBinding binding;PbamGuardEpoch epoch;
 if(!PbamBindNativeImageRun(log,h->Binding.dt,h->Binding.dt_bytes,h->Binding.slot,
  PBAM_CARRIER_IMAGE_CONSUME_STAGE,&expected,&binding) ||
  CompareMem(&binding,&h->Binding,sizeof binding) ||
  !PbamReadGuardEpoch(log,1024,&binding,now,&epoch) ||
  epoch.Before!=h->Epoch.Before || epoch.After!=h->Epoch.After || epoch.Deadline!=h->Epoch.Deadline)
  return EFI_ACCESS_DENIED;
 Last=now;return EFI_SUCCESS;
}
