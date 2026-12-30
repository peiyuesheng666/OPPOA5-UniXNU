/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
/* Necessary current-boot observations only. Not a DDR initialization,
 * exclusive ownership, all-DMA retirement or future lifetime grant.
 * Uses the existing fixed PSCI/USB/SDCC/DBM observation implementations.
 * No MMIO/SMC accessor, memory test, allocation or peripheral write here.
 */
#include "../../../../../BootShim/ReadOnlyCarrierDma.h"
#include "../../../../../BootShim/ReadOnlyPsci.h"
#include "../../../../../BootShim/ReadOnlyUsbWrapper.h"
typedef struct {
 PbamPsciSample Psci;
 PbamCarrierDmaSample Dma;
 PbamUsbWrapperSample Wrapper;
 unsigned Phase,Flags;
 int PsciResult,DmaResult,WrapperResult;
} PbamPhoneRamObservation;
#define PBAM_RAM_OBS_SELECTED 1u
#define PBAM_RAM_OBS_APS_OFF 2u
#define PBAM_RAM_OBS_USB_STOPPED 4u
#define PBAM_RAM_OBS_STORAGE_IDLE 8u
#define PBAM_RAM_OBS_DBM_BYPASS 16u
#define PBAM_RAM_OBS_COMPLETE 32u
#define PBAM_RAM_OBS_ALL 63u
static int PbamObservePhoneRamPrerequisites(const void *dt,unsigned bytes,
 unsigned long long affinity,PbamPsciQuery query,PbamDwc3Read32 read32,
 PbamPsciContinue next,void *opaque,PbamPhoneRamObservation *out) {
 if(!out)return -1;
 memset(out,0,sizeof *out);
 out->Phase=1;
 if(!query || !read32 || !next || next(opaque)!=1)return -1;
 unsigned own=8;
 for(unsigned i=0;i<8;i++)if(PbamPsciMpidrs[i]==affinity)own=i;
 out->Phase=2;
 /* Select every resource and the CPU topology before the first query/read. */
 if(own==8 || !PbamPsciSelect(dt,bytes) || !PbamDwc3Select(dt,bytes) ||
    !PbamSdccLegacySelect(dt,bytes))return -2;
 out->Flags=PBAM_RAM_OBS_SELECTED;
 out->Phase=3;
 out->PsciResult=PbamPsciObserve(dt,bytes,affinity,query,next,opaque,&out->Psci);
 if(out->PsciResult!=1)return -3;
 out->Phase=4;
 for(unsigned f=0;f<2;f++)for(unsigned i=0;i<8;i++)
  if(out->Psci.state[f][i]!=(i==own?0u:1u))return -4;
 out->Flags|=PBAM_RAM_OBS_APS_OFF;
 out->Phase=5;
 out->DmaResult=PbamCarrierDmaObserve(dt,bytes,read32,next,opaque,&out->Dma);
 if(out->DmaResult!=1 || out->Dma.stopped || out->Dma.reads!=16 ||
    out->Dma.usb.read_mask!=255 || out->Dma.storage.read_mask!=255 ||
    out->Dma.usb.flags!=7 || out->Dma.storage.flags!=7)return -5;
 out->Flags|=PBAM_RAM_OBS_USB_STOPPED|PBAM_RAM_OBS_STORAGE_IDLE;
 out->Phase=6;
 out->WrapperResult=PbamUsbWrapperObserve(dt,bytes,read32,next,opaque,&out->Wrapper);
 if(out->WrapperResult!=1 || out->Wrapper.reads!=2 || out->Wrapper.read_mask!=3 ||
    out->Wrapper.flags!=7)return -6;
 out->Flags|=PBAM_RAM_OBS_DBM_BYPASS;
 out->Phase=7;
 if(next(opaque)!=1)return -7;
 out->Phase=8;out->Flags|=PBAM_RAM_OBS_COMPLETE;
 return 1;
}
/* Compact v1 summary. Low byte is a failure phase or RAM preparation stage.
 * bits8..13 flags; bits16..20 PSCI attempts; bits24..28 MMIO attempts;
 * bit31 identifies v1. Not a raw register dump or ownership assertion.
 */
static unsigned PbamPhoneRamObservationSummary(const PbamPhoneRamObservation *out) {
 return 0x80000000u | (out->Phase&255u) | ((out->Flags&63u)<<8) |
  ((out->Psci.calls&31u)<<16) | (((out->Dma.reads+out->Wrapper.reads)&31u)<<24);
}
