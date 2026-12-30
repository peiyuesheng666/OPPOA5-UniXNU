#include "../../drivers/pbam00/iokit/Kernel/PbamAdrenoPageTables.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>

using Tables = PbamAdrenoPageTables;
using Result = Tables::Result;
static constexpr uint64_t PoolPA = 0x90000000;
alignas(4096) static uint64_t arena[16 * 512];

// Independent three-level hardware-style walk. Never calls the mapper to
// translate. Synthetic PAs name fixture bytes, not actual DMA allocations.
static uint64_t pte(uint64_t va) {
    uint64_t *page = arena;
    for (unsigned shift : {30u, 21u}) {
        const uint64_t entry = page[(va >> shift) & 0x1ff];
        if (!(entry & 1)) return 0;
        assert((entry & 0xfff) == 3);
        const uint64_t pa = entry & 0x0000fffffffff000ULL;
        assert(pa > PoolPA && pa < PoolPA + sizeof(arena));
        page = arena + (pa - PoolPA) / 8;
    }
    return page[(va >> 12) & 0x1ff];
}
static void expect(uint64_t va, uint64_t pa, bool writable) {
    const uint64_t entry = pte(va);
    assert((entry & 0x0000fffffffff000ULL) == (pa & ~0xfffULL));
    assert((entry & 3) == 3);
    assert((entry & 0xffc) == (writable ? 0xe40 : 0xec0));
    assert((entry & (3ULL << 53)) == (3ULL << 53));
}
static std::array<unsigned char, sizeof(arena)> snapshot() {
    std::array<unsigned char, sizeof(arena)> bytes;
    memcpy(bytes.data(), arena, sizeof(arena));
    return bytes;
}
static void unchanged(Tables &t, Result result, uint64_t va, uint64_t pa,
                      size_t count, bool writable = true) {
    const auto before = snapshot();
    const size_t used = t.usedTablePages();
    assert(t.map(va, pa, count, writable) == result);
    assert(before == snapshot());
    assert(t.usedTablePages() == used);
}
int main() {
    Tables t;
    assert(t.rootPhysical() == 0 && t.translationControl() == 0);
    assert(t.map(0x1000, 0x80000000, 4096, true) == Result::State);
    assert(t.init(arena + 1, sizeof(arena) - 8, PoolPA, 36) == Result::Alignment);
    assert(t.init(arena, sizeof(arena), PoolPA, 35) == Result::Range);
    assert(t.init(arena, sizeof(arena), (1ULL << 36) - 4096, 36) == Result::Range);
    assert(t.init(arena, sizeof(arena), PoolPA, 36) == Result::Ok);
    assert(t.rootPhysical() == PoolPA && t.usedTablePages() == 1);
    assert(t.translationControl() == 0x100802019ULL);
    assert(Tables::Mair0 == 0x44);
    assert(t.init(arena, sizeof(arena), PoolPA, 36) == Result::State);
    // A506 firmware can be above 4 GiB in GPU VA, independently of its PA.
    assert(t.map(0x100001000ULL, 0x180000000ULL, 12288, false) == Result::Ok);
    for (uint64_t n = 0; n < 3; ++n)
        expect(0x100001000ULL + n * 4096, 0x180000000ULL + n * 4096, false);
    assert(!pte(0x100000000ULL) && !pte(0x100004000ULL));
    // Ring/result buffers span the 2 MiB and 1 GiB table boundaries.
    assert(t.map(0x1ff000, 0x81000000, 12288, true) == Result::Ok);
    assert(t.map(0x3ffff000, 0x82000000, 12288, true) == Result::Ok);
    for (uint64_t n = 0; n < 3; ++n) {
        expect(0x1ff000 + n * 4096, 0x81000000 + n * 4096, true);
        expect(0x3ffff000 + n * 4096, 0x82000000 + n * 4096, true);
    }
    // Collision late in a request must not install its earlier free pages.
    unchanged(t, Result::Collision, 0x100000000ULL, 0x83000000, 8192);
    unchanged(t, Result::Collision, 0x1fe000, 0x83000000, 8192);
    unchanged(t, Result::Alignment, 0x1001, 0x83000000, 4096);
    unchanged(t, Result::Alignment, 0x1000, 0x83000001, 4096);
    unchanged(t, Result::Alignment, 0x1000, 0x83000000, 4095);
    unchanged(t, Result::Range, 0x1000, 0x83000000, 0);
    unchanged(t, Result::Range, 0, 0x83000000, 4096);
    unchanged(t, Result::Range, 1ULL << 39, 0x83000000, 4096);
    unchanged(t, Result::Range, (1ULL << 39) - 4096, 0x83000000, 8192);
    unchanged(t, Result::Range, 0x1000, 1ULL << 36, 4096);
    unchanged(t, Result::Range, 0x1000, (1ULL << 36) - 4096, 8192);
    unchanged(t, Result::Range, 0x1000, PoolPA - 4096, 8192);
    unchanged(t, Result::Range, 0x1000, PoolPA, 4096);
    unchanged(t, Result::Range, 0x1000, PoolPA + sizeof(arena) - 4096, 4096);
    unchanged(t, Result::Range, 0x1000, 0x83000000, Tables::MaxMappingBytes + 4096);
    t.seal();
    unchanged(t, Result::State, 0x1000, 0x83000000, 4096);
    // Exhaustion before any allocation or partial mapping (new L1 + two L3s).
    Tables tiny;
    assert(tiny.init(arena, 3 * 4096, PoolPA, 32) == Result::Ok);
    unchanged(tiny, Result::NoSpace, 0x1ff000, 0x80000000, 8192);
    assert(tiny.map(0x1000, 0x80000000, 4096, false) == Result::Ok);
    expect(0x1000, 0x80000000, false);
    unchanged(tiny, Result::NoSpace, 0x200000, 0x82000000, 4096);
    // Reject an invalid table descriptor rather than dereferencing it.
    arena[0] = 0x12345003;
    unchanged(tiny, Result::Corrupt, 0x1000, 0x82000000, 4096);
    puts("PASS synthetic SMMUv2 tables: independent walks, RO/RW + XN, 2MiB/1GiB boundaries, guards, atomic rejection, capacity, corruption, seal");
}
