/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * DEBUG one-boot AP + USB + SDCC + wrapper observation after fresh context.
 * Exactly 18 journal rows (33..50), 18 standard PSCI queries and 18 MMIO
 * reads. No peripheral/CPU writes, RAM test/release, HOB grant or guard change.
 */
#if !defined(PBAM_PHONE_LIFECYCLE_OBSERVATION) || \
    !defined(PBAM_NATIVE_DWC3_SNAPSHOT) || \
    !defined(PBAM_NATIVE_SDCC_LEGACY_SNAPSHOT) || \
    !defined(PBAM_NATIVE_USB_WRAPPER_SNAPSHOT) || \
    !defined(PBAM_CARRIER_CPU_ROOTS) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG fresh-context lifecycle observation required
#endif
#include <PiPei.h>
#include <Library/BaseMemoryLib.h>
#include <libfdt.h>
#include <string.h>
#include "CarrierFreshContextSec.h"
#include "../Tests/CarrierPhoneLoaderDxe/PhoneLoaderJournal.h"
#include "../Library/MemoryMapLib/Dwc3ObservationMapping.h"
#include "../Library/MemoryMapLib/SdccLegacyObservationMapping.h"
#include "../Library/MemoryMapLib/UsbWrapperObservationMapping.h"
#include "../../../../BootShim/ReadOnlyCarrierDma.h"
#include "../../../../BootShim/ReadOnlyPsci.h"
#include "../../../../BootShim/ReadOnlyUsbWrapper.h"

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

STATIC UINT16 PackStates(CONST unsigned state[8]) {
  UINT16 packed=0;
  for(UINTN i=0;i<8;i++) {
    if(state[i]>2)return 0xffff;
    packed|=(UINT16)(state[i]<<(i*2));
  }
  return packed;
}

STATIC BOOLEAN OtherCpusOff(CONST PbamPsciSample *sample,UINT64 affinity) {
  UINTN own=8;
  for(UINTN i=0;i<8;i++)if(PbamPsciMpidrs[i]==affinity)own=i;
  if(own==8)return FALSE;
  for(UINTN frame=0;frame<2;frame++)for(UINTN i=0;i<8;i++)
    if(sample->state[frame][i]!=(i==own?0u:1u))return FALSE;
  return TRUE;
}

STATIC VOID Frames(UINTN phase,CONST VOID *first,CONST VOID *second,
  CONST unsigned *addresses) {
  unsigned a[4],b[4];
  CopyMem(a,first,sizeof a);CopyMem(b,second,sizeof b);
  for(UINTN i=0;i<4;i++)
    PhoneLoaderEvent(phase+i,
      (EFI_STATUS)((UINT64)a[i]|((UINT64)b[i]<<32)),addresses[i]);
}

__attribute__((noreturn)) STATIC VOID Stop(EFI_STATUS status,UINTN value) {
  PhoneLoaderEvent(49,status,value);
  PhoneLoaderEvent(50,EFI_ABORTED,0);
  for(;;)__asm__ volatile("wfe":::"memory");
}

__attribute__((noinline,noreturn)) VOID PbamObservePhoneLifecycle(
  PbamFreshCarrierContext *context) {
  PBAM_DWC3_MAPPING_RESULT usb_map;
  PBAM_SDCC_LEGACY_MAPPING_RESULT storage_map;
  PBAM_USB_WRAPPER_MAPPING_RESULT wrapper_map;
  if(!Continue(context))Stop(EFI_TIMEOUT,0);

  EFI_STATUS status=PbamMapDwc3ObservationPage(
    (VOID *)(UINTN)context->ResourceFdt,context->FdtBytes,
    SEC_ARENA_BASE,context->ResourceFdt,&usb_map);
  if(EFI_ERROR(status) || !usb_map.mapping_verified)Stop(status,1);
  status=PbamMapSdccLegacyObservationPage(
    (VOID *)(UINTN)context->ResourceFdt,context->FdtBytes,
    SEC_ARENA_BASE,context->ResourceFdt,&storage_map);
  if(EFI_ERROR(status) || !storage_map.mapping_verified)Stop(status,2);
  status=PbamMapUsbWrapperObservationPage(
    (VOID *)(UINTN)context->ResourceFdt,context->FdtBytes,
    SEC_ARENA_BASE,context->ResourceFdt,&wrapper_map);
  if(EFI_ERROR(status) || !wrapper_map.mapping_verified || !Continue(context) ||
     !PbamInspectDwc3ObservationPage(SEC_ARENA_BASE,context->ResourceFdt) ||
     !PbamInspectSdccLegacyObservationPage(SEC_ARENA_BASE,context->ResourceFdt) ||
     !PbamInspectUsbWrapperObservationPage(SEC_ARENA_BASE,context->ResourceFdt))
    Stop(EFI_ACCESS_DENIED,3);
  PhoneLoaderEvent(33,EFI_SUCCESS,
    (UINT32)usb_map.pages_created|((UINT32)storage_map.pages_created<<8)|
    ((UINT32)wrapper_map.pages_created<<16));

  UINT64 el,raw;
  __asm__ volatile("mrs %0,CurrentEL\n mrs %1,mpidr_el1":"=r"(el),"=r"(raw));
  UINT64 affinity=raw&0xff00ffffffULL;
  BOOLEAN selected=el==4 && Continue(context) &&
    PbamPsciSelect((VOID *)(UINTN)context->ResourceFdt,(unsigned)context->FdtBytes);
  PhoneLoaderEvent(34,(EFI_STATUS)raw,(UINTN)el);
  if(!selected)Stop(EFI_ACCESS_DENIED,4);

  PbamPsciSample psci;
  int psci_result=PbamPsciObserve(
    (VOID *)(UINTN)context->ResourceFdt,(unsigned)context->FdtBytes,
    affinity,QueryPsci,Continue,context,&psci);
  PhoneLoaderEvent(35,
    (EFI_STATUS)((UINT64)psci.version|((UINT64)psci.features<<32)),0);
  PhoneLoaderEvent(36,
    (EFI_STATUS)((UINT32)PackStates(psci.state[0])|
      ((UINT32)PackStates(psci.state[1])<<16)),0);
  PhoneLoaderEvent(37,(EFI_STATUS)(UINT64)(INT64)psci_result,
    psci.calls|(psci.mask<<5)|(psci.stopped<<23));
  BOOLEAN aps_off=psci_result==1 && OtherCpusOff(&psci,affinity);
  if(psci_result!=1)Stop(EFI_DEVICE_ERROR,5);

  PbamCarrierDmaSample dma;
  int dma_result=PbamCarrierDmaObserve(
    (VOID *)(UINTN)context->ResourceFdt,(unsigned)context->FdtBytes,
    Read32,Continue,context,&dma);
  STATIC CONST unsigned usb_addresses[]={
    0x0700c120,0x0700c110,0x0700c704,0x0700c70c};
  STATIC CONST unsigned storage_addresses[]={
    0x07824078,0x0782402c,0x07824034,0x07824030};
  Frames(38,&dma.usb.frames[0],&dma.usb.frames[1],usb_addresses);
  Frames(42,&dma.storage.frames[0],&dma.storage.frames[1],storage_addresses);

  PbamUsbWrapperSample wrapper;
  int wrapper_result=PbamUsbWrapperObserve(
    (VOID *)(UINTN)context->ResourceFdt,(unsigned)context->FdtBytes,
    Read32,Continue,context,&wrapper);
  PhoneLoaderEvent(46,
    (EFI_STATUS)((UINT64)wrapper.general_cfg[0]|
      ((UINT64)wrapper.general_cfg[1]<<32)),
    PBAM_USB_WRAPPER_GENERAL_CFG);
  PhoneLoaderEvent(47,
    (EFI_STATUS)((UINT64)(UINT32)dma_result|
      ((UINT64)(UINT32)wrapper_result<<32)),
    (UINT16)dma.usb_result|((UINT32)(UINT16)dma.storage_result<<16));
  PhoneLoaderEvent(48,
    (EFI_STATUS)((UINT64)dma.reads|((UINT64)wrapper.reads<<16)|
      ((UINT64)dma.usb.read_mask<<32)|((UINT64)dma.storage.read_mask<<40)|
      ((UINT64)wrapper.read_mask<<48)),
    dma.usb.flags|(dma.storage.flags<<8)|(wrapper.flags<<16)|
      ((UINT32)aps_off<<24));
  BOOLEAN bypass=(wrapper.flags&PBAM_USB_WRAPPER_BYPASS_OBSERVED)!=0;
  BOOLEAN complete=dma_result==1 && wrapper_result==1 && aps_off && bypass &&
    Continue(context);
  Stop(complete?EFI_SUCCESS:EFI_NOT_READY,
    (UINT32)complete|((UINT32)aps_off<<1)|((UINT32)bypass<<2));
}
