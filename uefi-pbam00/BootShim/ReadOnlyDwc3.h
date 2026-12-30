#pragma once
/* PBAM00 diagnostic selector, NOT a DMA/RAM ownership gate.
 * No hardware accessor or firmware caller is supplied. A future caller must
 * independently arrange clocks, ordered reads, accessible mappings and an
 * already-armed recovery guard: a callback cannot contain bus faults/stalls.
 * This does not reset, halt, poll, acknowledge, or reconfigure the controller.
 */
#include <libfdt.h>
#include <string.h>

typedef int (*PbamDwc3Read32)(void *, unsigned long long, unsigned *);
typedef struct { unsigned id, gctl, dctl, dsts; } PbamDwc3Frame;
typedef struct {
    PbamDwc3Frame frames[2];
    unsigned read_mask; /* bits 0..7: successful reads, including rejected values */
    unsigned flags;
} PbamDwc3Sample;
#define PBAM_DWC3_COMPLETE 1u
#define PBAM_DWC3_STABLE_CONTROL 2u
/* Only two sampled RUN_STOP=0/DEVCTRLHLT=1 observations. NOT DMA clearance. */
#define PBAM_DWC3_STOPPED_OBSERVED 4u

enum {
    PBAM_DWC3_OK = 1,
    PBAM_DWC3_BAD_ARGUMENT = -1,
    PBAM_DWC3_BAD_FDT = -2,
    PBAM_DWC3_READ_FAILED = -3,
    PBAM_DWC3_UNKNOWN_ID = -4,
    PBAM_DWC3_UNSUPPORTED_ROLE = -5,
    PBAM_DWC3_RESET_OBSERVED = -6,
    PBAM_DWC3_ONES_VALUE = -7,
    PBAM_DWC3_UNSTABLE_CONTROL = -8
};

static int PbamDwc3Enabled(const void *dt, int node) {
    int length;
    const char *p = fdt_getprop(dt, node, "status", &length);
    return p ? ((length == 3 && !memcmp(p, "ok", 3)) ||
                (length == 5 && !memcmp(p, "okay", 5))) :
               length == -FDT_ERR_NOTFOUND;
}

static int PbamDwc3Words(const void *dt, int node, const char *name,
                         const unsigned *expected, unsigned words) {
    int length;
    const fdt32_t *p = fdt_getprop(dt, node, name, &length);
    if (!p || length != (int)(words * sizeof(*p))) return 0;
    for (unsigned i = 0; i < words; ++i)
        if (fdt32_ld(p + i) != expected[i]) return 0;
    return 1;
}

static int PbamDwc3Compatible(const void *dt, int node, const char *expected,
                              unsigned bytes) {
    int length;
    const char *p = fdt_getprop(dt, node, "compatible", &length);
    return p && length == (int)bytes && !memcmp(p, expected, bytes);
}

static int PbamDwc3Select(const void *dt, unsigned length) {
    /* The caller must supply a readable buffer of at least length bytes. */
    static const unsigned one[] = {1}, two[] = {2};
    if (!dt || length < sizeof(struct fdt_header) || fdt_check_full(dt, length) ||
        !PbamDwc3Words(dt, 0, "#address-cells", two, 1) ||
        !PbamDwc3Words(dt, 0, "#size-cells", two, 1) ||
        !PbamDwc3Enabled(dt, 0)) return 0;
    static const unsigned board[] = {11, 1, 18031}, msm[] = {338, 0};
    if (!PbamDwc3Words(dt, 0, "qcom,board-id", board, 3) ||
        !PbamDwc3Words(dt, 0, "qcom,msm-id", msm, 2)) return 0;
    int soc = fdt_path_offset(dt, "/soc"), size;
    static const unsigned ranges[] = {0, 0, 0, 0xffffffffu};
    if (soc < 0 || !PbamDwc3Words(dt, soc, "#address-cells", one, 1) ||
        !PbamDwc3Words(dt, soc, "#size-cells", one, 1) || !PbamDwc3Enabled(dt, soc) ||
        !PbamDwc3Words(dt, soc, "ranges", ranges, 4)) return 0;
    int wrapper = fdt_path_offset(dt, "/soc/ssusb@7000000");
    static const unsigned wrapper_reg[] = {0x07000000, 0xfc000, 0x7e000, 0x400};
    static const char names[] = "core_base\0ahb2phy_base";
    static const char wrapper_compat[] = "qcom,dwc-usb3-msm";
    if (wrapper < 0 || fdt_parent_offset(dt, wrapper) != soc ||
        !PbamDwc3Compatible(dt, wrapper, wrapper_compat, sizeof(wrapper_compat)) ||
        !PbamDwc3Enabled(dt, wrapper) ||
        !PbamDwc3Words(dt, wrapper, "#address-cells", one, 1) ||
        !PbamDwc3Words(dt, wrapper, "#size-cells", one, 1) ||
        !PbamDwc3Words(dt, wrapper, "reg", wrapper_reg, 4)) return 0;
    const void *p = fdt_getprop(dt, wrapper, "ranges", &size);
    if (!p || size != 0) return 0; /* identity mapping, not a guessed translation */
    p = fdt_getprop(dt, wrapper, "reg-names", &size);
    if (!p || size != (int)sizeof(names) || memcmp(p, names, sizeof(names))) return 0;
    int node = fdt_path_offset(dt, "/soc/ssusb@7000000/dwc3@7000000");
    static const unsigned reg[] = {0x07000000, 0xc8d0};
    static const char compat[] = "snps,dwc3";
    return node >= 0 && fdt_parent_offset(dt, node) == wrapper &&
        PbamDwc3Compatible(dt, node, compat, sizeof(compat)) &&
        PbamDwc3Enabled(dt, node) && PbamDwc3Words(dt, node, "reg", reg, 2);
}

static int PbamDwc3KnownId(unsigned id) {
    /* Linux 4.19 DWC3 revision constants, plus pinned LK's 2.03a POR ID.
     * These are format/semantic references, NOT A35 source identity. Unknown
     * IDs and DWC3.1 are deliberately not probed beyond GSNPSID.
     */
    static const unsigned ids[] = {
        0x5533173a, 0x5533175a, 0x5533180a, 0x5533183a, 0x5533185a,
        0x5533187a, 0x5533188a, 0x5533190a, 0x5533194a, 0x5533200a,
        0x5533202a, 0x5533203a, 0x5533210a, 0x5533220a, 0x5533230a,
        0x5533240a, 0x5533250a, 0x5533260a, 0x5533270a, 0x5533280a,
        0x5533290a, 0x5533300a, 0x5533310a
    };
    for (unsigned i = 0; i < sizeof(ids)/sizeof(ids[0]); ++i)
        if (ids[i] == id) return 1;
    return 0;
}

static int PbamDwc3Read(PbamDwc3Read32 read32, void *context,
                       unsigned long long address, unsigned index,
                       unsigned *destination, PbamDwc3Sample *out) {
    unsigned value = 0;
    if (read32(context, address, &value) != 1) return PBAM_DWC3_READ_FAILED;
    *destination = value;
    out->read_mask |= 1u << index;
    return value == 0xffffffffu ? PBAM_DWC3_ONES_VALUE : PBAM_DWC3_OK;
}

static int PbamDwc3Snapshot(const void *dt, unsigned length,
                            PbamDwc3Read32 read32, void *context,
                            PbamDwc3Sample *out) {
    if (!out) return PBAM_DWC3_BAD_ARGUMENT;
    memset(out, 0, sizeof(*out));
    if (!read32) return PBAM_DWC3_BAD_ARGUMENT;
    if (!PbamDwc3Select(dt, length)) return PBAM_DWC3_BAD_FDT;
    /* Addresses are fixed, allowlisted, and inside the exact selected child
     * extent. No writes and at most eight callback invocations, with no delay.
     */
    for (unsigned frame = 0; frame != 2; ++frame) {
        PbamDwc3Frame *f = &out->frames[frame];
        int status = PbamDwc3Read(read32, context, 0x0700c120ULL,
                                  frame*4, &f->id, out);
        if (status != PBAM_DWC3_OK) return status;
        if (!PbamDwc3KnownId(f->id)) return PBAM_DWC3_UNKNOWN_ID;
        status = PbamDwc3Read(read32, context, 0x0700c110ULL,
                              frame*4+1, &f->gctl, out);
        if (status != PBAM_DWC3_OK) return status;
        if (f->gctl & 0x800u) return PBAM_DWC3_RESET_OBSERVED;
        if (((f->gctl >> 12) & 3u) != 2) return PBAM_DWC3_UNSUPPORTED_ROLE;
        status = PbamDwc3Read(read32, context, 0x0700c704ULL,
                              frame*4+2, &f->dctl, out);
        if (status != PBAM_DWC3_OK) return status;
        if (f->dctl & 0x40000000u) return PBAM_DWC3_RESET_OBSERVED;
        status = PbamDwc3Read(read32, context, 0x0700c70cULL,
                              frame*4+3, &f->dsts, out);
        if (status != PBAM_DWC3_OK) return status;
    }
    out->flags = PBAM_DWC3_COMPLETE;
    const PbamDwc3Frame *a = &out->frames[0], *b = &out->frames[1];
    /* Full GCTL/DCTL equality is deliberately conservative. DSTS contains
     * a changing frame counter: only DEVCTRLHLT is compared/interpreted.
     */
    if (a->id != b->id || a->gctl != b->gctl || a->dctl != b->dctl ||
        ((a->dsts ^ b->dsts) & 0x400000u)) return PBAM_DWC3_UNSTABLE_CONTROL;
    out->flags |= PBAM_DWC3_STABLE_CONTROL;
    if (!(a->dctl & 0x80000000u) && (a->dsts & 0x400000u))
        out->flags |= PBAM_DWC3_STOPPED_OBSERVED;
    /* Even a stopped sample makes NO statement about DBM/BAM/IPA, pending
     * bus traffic, request buffers, future reactivation, or other DMA engines.
     */
    return PBAM_DWC3_OK;
}
