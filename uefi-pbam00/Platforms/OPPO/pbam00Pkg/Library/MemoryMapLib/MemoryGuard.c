/* Early platform filter, usable before allocation. The caller supplies actual
 * DRAM banks and all live ranges (including DT, initrd, loader and firmware).
 * A successful check is NOT a substitute for validating the handoff source. */
#include "Handoff.h"
static const Span reserved[] = {
#include "Reserved.inc"
};
static int overlaps(Phys base, Phys end, Span r) {
    return base < r.end && r.base < end;
}
int PbamCandidateFits(Phys base, Phys bytes, const Span *banks, unsigned nb,
                      const Span *live, unsigned nl) {
    Phys end = base + bytes;
    if (!banks || !nb || !live || !nl || end <= base || ((base | bytes) & 4095)) return 0;
    int within = 0;
    for (unsigned i = 0; i < nb; ++i) {
        if (banks[i].end <= banks[i].base) return 0;
        if (base >= banks[i].base && end <= banks[i].end) within = 1;
    }
    if (!within) return 0;
    for (unsigned i = 0; i < sizeof reserved / sizeof *reserved; ++i)
        if (overlaps(base, end, reserved[i])) return 0;
    for (unsigned i = 0; i < nl; ++i)
        if (live[i].end <= live[i].base || overlaps(base, end, live[i])) return 0;
    return 1;
}
#ifdef HOST_TEST
#include <assert.h>
int main(void) {
    const Span simulated[] = {{0x80000000, 0xa0000000}};
    const Span loader[] = {{0x80000000, 0x82000000}};
#define FIT(b,n) PbamCandidateFits(b,n,simulated,1,loader,1)
    assert(!FIT(0x90800000,0xb800000)); /* onclite HLOS Free 2 */
    assert(!FIT(0x91400000,4096));
    assert(!FIT(0x849ff000,8192));
    assert(FIT(0x849ff000,4096));
    assert(!FIT(0x81000000,4096));
    assert(!FIT(0x80000000,0));
    assert(!FIT(0xfffffffffffff000ULL,8192));
    assert(!FIT(0x9ffff000,8192));
    assert(!FIT(0x91500001,4096));
    assert(!PbamCandidateFits(0x91500000,4096,0,0,loader,1));
    assert(!PbamCandidateFits(0x91500000,4096,simulated,1,0,0));
    for (unsigned i=0;i<sizeof reserved/sizeof *reserved;++i)
        assert(!FIT(reserved[i].base, reserved[i].end-reserved[i].base));
}
#endif

