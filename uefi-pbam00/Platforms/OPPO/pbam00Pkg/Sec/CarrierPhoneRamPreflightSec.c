/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * DEBUG necessary current-boot preflight before the experimental RAM writes.
 * Query/read schedule inherited from the terminal lifecycle diagnostic:
 * at most 18 standard PSCI queries and 18 read-only MMIO accesses.
 * No clock/reset/peripheral writes, RAM grant or watchdog changes.
 */
#if !defined(PBAM_PHONE_BOOT_RAM_EXPERIMENT) || \
    !defined(PBAM_NATIVE_DWC3_SNAPSHOT) || \
    !defined(PBAM_NATIVE_SDCC_LEGACY_SNAPSHOT) || \
    !defined(PBAM_NATIVE_USB_WRAPPER_SNAPSHOT) || \
    !defined(PBAM_CARRIER_CPU_ROOTS) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG phone RAM fresh-context observation required
#endif
#include <PiPei.h>
#include "CarrierFreshContextSec.h"
#include "BoardLayout.h"
#include "../Library/MemoryMapLib/PhoneRamObservation.h"
#include "../Library/MemoryMapLib/Dwc3ObservationMapping.h"
#include "../Library/MemoryMapLib/SdccLegacyObservationMapping.h"
#include "../Library/MemoryMapLib/UsbWrapperObservationMapping.h"
EFI_STATUS PbamCheckCarrierCpuRoots(VOID);
STATIC int Continue(void *opaque) {
  PbamFreshCarrierContext *context=opaque;
  return !EFI_ERROR(PbamCarrierNativeContinue(&context->Native));
}

STATIC int Read32(void *opaque,unsigned long long address,unsigned *value) {
  (VOID)opaque;
  __asm__ volatile("dsb sy":::"memory");
  *value=*(CONST volatile UINT32 *)(UINTN)address;
  __asm__ volatile("dsb sy":::"memory");
  return 1;
}

__attribute__((noinline)) STATIC int QueryPsci(
  void *opaque,unsigned fid,unsigned argument,unsigned level,unsigned *value
  ) {
  (VOID)opaque;
  if(!value || level || !((fid==PBAM_PSCI_VERSION && !argument) ||
     (fid==PBAM_PSCI_FEATURES && argument==PBAM_PSCI_AFFINITY64) ||
     (fid==PBAM_PSCI_AFFINITY64 &&
      (argument<=3 || (argument>=0x100 && argument<=0x103)))))return 0;
  register UINT64 x0 __asm__("x0")=fid;
  register UINT64 x1 __asm__("x1")=argument;
  register UINT64 x2 __asm__("x2")=level;
  register UINT64 x3 __asm__("x3")=0;
  __asm__ volatile("dsb sy\n smc #0\n isb"
    :"+r"(x0),"+r"(x1),"+r"(x2),"+r"(x3)::
     "x4","x5","x6","x7","x8","x9","x10","x11","x12","x13",
     "x14","x15","x16","x17","memory","cc");
  *value=(UINT32)x0;
  return 1;
}


EFI_STATUS PbamCheckPhoneRamCurrentBoot(PbamFreshCarrierContext *context,UINT32 *summary) {
 if(!summary)return EFI_INVALID_PARAMETER;
 *summary=0x80000040u;
 if(!context || context->Version!=1 || context->Bytes!=sizeof *context ||
    context->FdtBytes>0x200000 || !Continue(context))return EFI_INVALID_PARAMETER;
 EFI_STATUS status=PbamCheckCarrierCpuRoots();
 if(EFI_ERROR(status))return status;
 CONST VOID *dt=(CONST VOID *)(UINTN)context->ResourceFdt;
 PBAM_DWC3_MAPPING_RESULT usb;
 PBAM_SDCC_LEGACY_MAPPING_RESULT storage;
 PBAM_USB_WRAPPER_MAPPING_RESULT wrapper;
 *summary=0x80000041u;
 status=PbamMapDwc3ObservationPage(dt,context->FdtBytes,
   SEC_ARENA_BASE,context->ResourceFdt,&usb);
 if(EFI_ERROR(status))return status;
 if(!usb.mapping_verified)return EFI_ACCESS_DENIED;
 *summary=0x80000042u;
 status=PbamMapSdccLegacyObservationPage(dt,context->FdtBytes,
   SEC_ARENA_BASE,context->ResourceFdt,&storage);
 if(EFI_ERROR(status))return status;
 if(!storage.mapping_verified)return EFI_ACCESS_DENIED;
 *summary=0x80000043u;
 status=PbamMapUsbWrapperObservationPage(dt,context->FdtBytes,
   SEC_ARENA_BASE,context->ResourceFdt,&wrapper);
 if(EFI_ERROR(status))return status;
 if(!wrapper.mapping_verified)return EFI_ACCESS_DENIED;
 *summary=0x80000044u;
 if(!Continue(context) ||
    !PbamInspectDwc3ObservationPage(SEC_ARENA_BASE,context->ResourceFdt) ||
    !PbamInspectSdccLegacyObservationPage(SEC_ARENA_BASE,context->ResourceFdt) ||
    !PbamInspectUsbWrapperObservationPage(SEC_ARENA_BASE,context->ResourceFdt))
  return EFI_ACCESS_DENIED;
 UINT64 el,raw;
 __asm__ volatile("mrs %0,CurrentEL\n mrs %1,mpidr_el1":"=r"(el),"=r"(raw));
 if(el!=4)return EFI_UNSUPPORTED;
 PbamPhoneRamObservation observation;
 int result=PbamObservePhoneRamPrerequisites(dt,(unsigned)context->FdtBytes,
   raw&0xff00ffffffULL,QueryPsci,Read32,Continue,context,&observation);
 *summary=PbamPhoneRamObservationSummary(&observation);
 if(result!=1 || observation.Flags!=PBAM_RAM_OBS_ALL)return EFI_NOT_READY;
 status=PbamCheckCarrierCpuRoots();
 if(EFI_ERROR(status)){*summary=(*summary&~255u)|0x45u;return status;}
 if(!Continue(context))return EFI_TIMEOUT;
 return EFI_SUCCESS;
}
