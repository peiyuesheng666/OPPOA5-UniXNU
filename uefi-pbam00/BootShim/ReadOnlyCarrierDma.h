/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
/* Two controllers in one fresh-context epoch. Observation only: no ownership,
 * AP retirement, complete DMA retirement, RAM grant or XNU entry is implied. */
#include "ReadOnlyDwc3.h"
#include "ReadOnlySdccLegacy.h"
typedef int (*PbamCarrierDmaContinue)(void *);
typedef struct {
    PbamDwc3Sample usb;
    PbamSdccLegacySample storage;
    int usb_result, storage_result;
    unsigned reads, stopped;
} PbamCarrierDmaSample;
typedef struct {
    PbamDwc3Read32 read;
    PbamCarrierDmaContinue next;
    void *context;
    PbamCarrierDmaSample *sample;
} PbamCarrierDmaReader;
static int PbamCarrierDmaRead(void *opaque, unsigned long long address, unsigned *value) {
    PbamCarrierDmaReader *r = opaque;
    if (!value || r->sample->stopped || r->sample->reads >= 16 ||
        r->next(r->context) != 1) {
        r->sample->stopped = 1;
        return 0;
    }
    /* Never accept arbitrary MMIO from a future selector change. */
    const unsigned long long allowed[] = {
        0x0700c120, 0x0700c110, 0x0700c704, 0x0700c70c,
        0x07824078, 0x0782402c, 0x07824034, 0x07824030
    };
    unsigned found = 0;
    for (unsigned i=0; i<8; ++i) if (address == allowed[i]) found=1;
    if (!found) { r->sample->stopped=1; return 0; }
    r->sample->reads++;
    if (r->read(r->context, address, value) != 1 || r->next(r->context) != 1) {
        r->sample->stopped = 1;
        return 0;
    }
    return 1;
}
static int PbamCarrierDmaObserve(const void *dt, unsigned bytes,
    PbamDwc3Read32 read, PbamCarrierDmaContinue next, void *context,
    PbamCarrierDmaSample *sample) {
    if (!sample) return -1;
    memset(sample,0,sizeof(*sample));
    if (!read || !next) return -1;
    /* Both selections must pass before the first hardware read. */
    if (!PbamDwc3Select(dt,bytes) || !PbamSdccLegacySelect(dt,bytes)) return -2;
    PbamCarrierDmaReader reader={read,next,context,sample};
    sample->usb_result=PbamDwc3Snapshot(dt,bytes,PbamCarrierDmaRead,&reader,&sample->usb);
    if (sample->usb_result != PBAM_DWC3_OK || sample->usb.flags != 7 || sample->stopped) return -3;
    sample->storage_result=PbamSdccLegacySnapshot(dt,bytes,PbamCarrierDmaRead,&reader,&sample->storage);
    if (sample->storage_result != PBAM_SDCC_LEGACY_OK || sample->storage.flags != 7 ||
        sample->stopped || next(context) != 1) return -4;
    return sample->reads == 16 ? 1 : -5;
}
