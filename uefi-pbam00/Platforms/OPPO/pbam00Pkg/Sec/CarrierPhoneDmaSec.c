/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * DEBUG one-boot USB+SDCC observation, after fresh stack/context reconstruction.
 * No peripheral writes, RAM tests/releases, HOB ownership or guard changes.
 * Stops before DXE. Do not use sampled idle bits as a memory ownership grant.
 */
#if !defined(PBAM_PHONE_CARRIER_DMA_OBSERVATION) || !defined(PBAM_CARRIER_CPU_ROOTS) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG fresh-context phone observation required
#endif
#include <PiPei.h>
#include <Library/BaseMemoryLib.h>
#include <libfdt.h>
#include <string.h>
#include "CarrierFreshContextSec.h"
#include "../Tests/CarrierPhoneLoaderDxe/PhoneLoaderJournal.h"
#include "../Library/MemoryMapLib/Dwc3ObservationMapping.h"
#include "../Library/MemoryMapLib/SdccLegacyObservationMapping.h"
#include "../../../../BootShim/ReadOnlyCarrierDma.h"
__attribute__((noreturn)) VOID PbamCarrierFreshContextRefuse(EFI_STATUS Status);
STATIC int Continue(void *opaque) {
    PbamFreshCarrierContext *c=opaque;
    return !EFI_ERROR(PbamCarrierNativeContinue(&c->Native));
}
STATIC int Read(void *opaque,unsigned long long address,unsigned *value) {
    (VOID)opaque;
    __asm__ volatile("dsb sy":::"memory");
    *value=*(CONST volatile UINT32 *)(UINTN)address;
    __asm__ volatile("dsb sy":::"memory");
    return 1;
}
STATIC VOID Frames(UINTN phase,CONST VOID *first,CONST VOID *second,CONST unsigned *addresses) {
    unsigned a[4],b[4];
    CopyMem(a,first,sizeof a); CopyMem(b,second,sizeof b);
    for (UINTN i=0;i<4;i++)
        PhoneLoaderEvent(phase+i,(EFI_STATUS)((UINT64)a[i]|((UINT64)b[i]<<32)),addresses[i]);
}
__attribute__((noinline,noreturn)) VOID PbamObservePhoneCarrierDma(PbamFreshCarrierContext *c) {
    PBAM_DWC3_MAPPING_RESULT usb;
    PBAM_SDCC_LEGACY_MAPPING_RESULT storage;
    if (!Continue(c)) PbamCarrierFreshContextRefuse(EFI_TIMEOUT);
    EFI_STATUS s=PbamMapDwc3ObservationPage((VOID *)(UINTN)c->ResourceFdt,c->FdtBytes,
        SEC_ARENA_BASE,c->ResourceFdt,&usb);
    PhoneLoaderEvent(34,s,usb.pages_created);
    if (EFI_ERROR(s) || !usb.mapping_verified || !Continue(c)) PbamCarrierFreshContextRefuse(EFI_ACCESS_DENIED);
    s=PbamMapSdccLegacyObservationPage((VOID *)(UINTN)c->ResourceFdt,c->FdtBytes,
        SEC_ARENA_BASE,c->ResourceFdt,&storage);
    PhoneLoaderEvent(35,s,storage.pages_created);
    if (EFI_ERROR(s) || !storage.mapping_verified || !Continue(c) ||
        !PbamInspectDwc3ObservationPage(SEC_ARENA_BASE,c->ResourceFdt) ||
        !PbamInspectSdccLegacyObservationPage(SEC_ARENA_BASE,c->ResourceFdt))
        PbamCarrierFreshContextRefuse(EFI_ACCESS_DENIED);
    PbamCarrierDmaSample sample;
    int result=PbamCarrierDmaObserve((VOID *)(UINTN)c->ResourceFdt,(unsigned)c->FdtBytes,Read,Continue,c,&sample);
    STATIC CONST unsigned usb_addresses[]={0x0700c120,0x0700c110,0x0700c704,0x0700c70c};
    STATIC CONST unsigned storage_addresses[]={0x07824078,0x0782402c,0x07824034,0x07824030};
    Frames(40,&sample.usb.frames[0],&sample.usb.frames[1],usb_addresses);
    Frames(44,&sample.storage.frames[0],&sample.storage.frames[1],storage_addresses);
    /* Raw phase40..47 status fields are two UINT32 values, NOT EFI_STATUS. */
    PhoneLoaderEvent(48,(EFI_STATUS)((UINT64)(UINT32)sample.usb_result|((UINT64)(UINT32)sample.storage_result<<32)),
        sample.usb.read_mask|(sample.storage.read_mask<<8)|(sample.usb.flags<<16)|(sample.storage.flags<<24));
    PhoneLoaderEvent(49,result==1?EFI_SUCCESS:EFI_DEVICE_ERROR,sample.reads|(sample.stopped<<16));
    PhoneLoaderEvent(50,EFI_ABORTED,0); /* intentional terminal observation, no DXE/loader/XNU */
    for (;;) __asm__ volatile("wfe":::"memory");
}
