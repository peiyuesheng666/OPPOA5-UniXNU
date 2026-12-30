// SPDX-License-Identifier: BSD-2-Clause-Patent
// Tests the production header with host-only IOKit allocation/cache failures.
// Real XNU API compilation is a separate check; this never exercises hardware.
#include "../../drivers/pbam00/iokit/Kernel/PbamAdrenoDma.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

task_t kernel_task = reinterpret_cast<void *>(1);
size_t adrenoTestPageMask = 4095;
static constexpr IOReturn PrepareError = -100, FlushError = -101;
static unsigned allocations, prepares, completes, releases, flushes, barriers;
static unsigned failAlloc, failPrepare, failFlush, badAt;
static unsigned physicalBits = 36;
enum class Fault { None, NullCpu, MisalignedCpu, ZeroPa, MisalignedPa,
                   ShortSegment, BeyondLimit, CrossLimit };
static Fault fault;
static std::vector<IOBufferMemoryDescriptor *> live;

static void reset() {
    assert(live.empty());
    allocations = prepares = completes = releases = flushes = barriers = 0;
    failAlloc = failPrepare = failFlush = badAt = 0;
    fault = Fault::None;
}
IOBufferMemoryDescriptor *IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
    task_t task, IOOptionBits options, uint64_t bytes, uint64_t mask) {
    assert(task == kernel_task && mask == (uint64_t(1) << physicalBits) - 1);
    assert(options == (kIODirectionInOut | kIOMemoryPhysicallyContiguous | kIOMemoryMapperNone));
    assert(bytes && bytes <= PbamAdrenoDmaBuffer::MaxBytes && !(bytes & PAGE_MASK));
    if (++allocations == failAlloc) return nullptr;
    auto *d = new IOBufferMemoryDescriptor;
    d->bytes = bytes;
    d->ordinal = allocations;
    d->physical = 0x80000000ULL + allocations * 0x200000ULL;
    assert(posix_memalign(&d->storage, PAGE_MASK + 1, bytes) == 0);
    memset(d->storage, 0xa5, bytes); // Allocation must be explicitly zeroed.
    if (d->ordinal == badAt) {
        if (fault == Fault::ZeroPa) d->physical = 0;
        if (fault == Fault::MisalignedPa) ++d->physical;
        if (fault == Fault::BeyondLimit) d->physical = uint64_t(1) << physicalBits;
        if (fault == Fault::CrossLimit) d->physical = (uint64_t(1) << physicalBits) - 4096;
    }
    live.push_back(d);
    return d;
}
IOReturn IOBufferMemoryDescriptor::prepare(IOOptionBits direction) {
    assert(direction == kIODirectionInOut && !prepared);
    ++prepares;
    if (ordinal == failPrepare) return PrepareError;
    prepared = true;
    return kIOReturnSuccess;
}
IOReturn IOBufferMemoryDescriptor::complete(IOOptionBits direction) {
    assert(direction == kIODirectionInOut && prepared);
    prepared = false;
    ++completes;
    return kIOReturnSuccess;
}
addr64_t IOBufferMemoryDescriptor::getPhysicalSegment(
    uint64_t offset, IOByteCount *length, IOOptionBits options) {
    assert(prepared && !offset && options == kIOMemoryMapperNone);
    *length = ordinal == badAt && fault == Fault::ShortSegment ? bytes - 1 : bytes;
    return physical;
}
void *IOBufferMemoryDescriptor::getBytesNoCopy() {
    assert(prepared);
    if (ordinal == badAt && fault == Fault::NullCpu) return nullptr;
    if (ordinal == badAt && fault == Fault::MisalignedCpu)
        return static_cast<char *>(storage) + 1;
    return storage;
}
void IOBufferMemoryDescriptor::release() {
    assert(!prepared);
    const auto it = std::find(live.begin(), live.end(), this);
    assert(it != live.end());
    live.erase(it);
    free(storage);
    ++releases;
    delete this;
}
IOReturn IOFlushProcessorCache(task_t task, IOVirtualAddress address, IOByteCount bytes) {
    assert(task == kernel_task);
    const auto it = std::find_if(live.begin(), live.end(), [=](const auto *d) {
        return reinterpret_cast<IOVirtualAddress>(d->storage) == address;
    });
    assert(it != live.end() && (*it)->prepared && (*it)->bytes == bytes);
    return ++flushes == failFlush ? FlushError : kIOReturnSuccess;
}
void OSSynchronizeIO() { assert(flushes == 5); ++barriers; }

using Memory = PbamAdrenoBootstrapMemory;
static const uint32_t pm4[] = {0xdeadbeef, 0x1234500b, 0x11223344, 0x55667788, 0x90abcdef};
static const uint32_t pfp[] = {0xcafebabe, 0x76543001, 0xaabbccdd, 0xeeff0022};
static IOReturn stage(Memory &m) { return m.stage(pm4, sizeof(pm4), pfp, sizeof(pfp), physicalBits); }
static void hidden(const Memory &m) {
    assert(!m.staged() && !m.rootPhysical() && !m.translationControl());
    assert(!m.pm4Words() && !m.pfpWords() && !m.pm4Version() && !m.pfpVersion());
    assert(!m.ringCpu() && !m.resultCpu());
}
static const uint8_t *atPhysical(uint64_t pa) {
    for (const auto *d : live)
        if (pa >= d->physical && pa - d->physical < d->bytes)
            return static_cast<const uint8_t *>(d->storage) + pa - d->physical;
    assert(false && "page table points outside live pinned allocations");
    return nullptr;
}
// Independent three-level walk against the descriptor fixtures.
static uint64_t leaf(const Memory &m, uint64_t iova) {
    uint64_t pa = m.rootPhysical();
    for (unsigned shift : {30u, 21u, 12u}) {
        const auto *page = reinterpret_cast<const uint64_t *>(atPhysical(pa));
        const uint64_t entry = page[(iova >> shift) & 511u];
        if (!entry || shift == 12) return entry;
        assert((entry & 4095u) == 3u);
        pa = entry & 0x0000fffffffff000ULL;
    }
    std::abort();
}
static void checkMapping(const Memory &m, uint64_t iova, const void *expected,
                         size_t count, bool writable) {
    const uint64_t entry = leaf(m, iova);
    assert((entry & 4095u) == (writable ? 0xe43u : 0xec3u));
    assert((entry & (3ULL << 53)) == (3ULL << 53));
    const uint64_t pa = entry & 0x0000fffffffff000ULL;
    assert(!memcmp(atPhysical(pa), expected, count));
    // Check all allocator-rounded pages and their zeroed tails, not only data.
    const auto it = std::find_if(live.begin(), live.end(), [=](auto *d) { return d->physical == pa; });
    assert(it != live.end());
    const auto *bytes = static_cast<const uint8_t *>((*it)->storage);
    for (size_t i = count; i < (*it)->bytes; ++i) assert(!bytes[i]);
    for (size_t i = 0; i < (*it)->bytes; i += 4096)
        assert((leaf(m, iova + i) & 0x0000fffffffff000ULL) == pa + i);
    assert(!leaf(m, iova - 4096) && !leaf(m, iova + (*it)->bytes));
}
int main(int argc, char **argv) {
    assert(argc == 1 || argc == 3);
    for (size_t pageMask : {size_t(4095), size_t(16383)}) {
        adrenoTestPageMask = pageMask;
        for (unsigned bits : {32u, 36u, 40u}) {
            physicalBits = bits;
            reset();
            {
                Memory m;
                hidden(m);
                assert(stage(m) == kIOReturnSuccess && m.staged());
                assert(allocations == 5 && prepares == 5 && flushes == 5 && barriers == 1);
                assert(m.rootPhysical() == live[0]->physical);
                const uint64_t ips = bits == 32 ? 0 : bits == 36 ? 1 : 2;
                assert(m.translationControl() == (ips << 32 | 0x802019ULL));
                assert(m.pm4Words() == 4 && m.pfpWords() == 3);
                assert(m.pm4Version() == pm4[1] && m.pfpVersion() == pfp[1]);
                checkMapping(m, Memory::Pm4Iova, pm4 + 1, sizeof(pm4) - 4, false);
                checkMapping(m, Memory::PfpIova, pfp + 1, sizeof(pfp) - 4, false);
                const uint8_t zero = 0;
                checkMapping(m, Memory::RingIova, &zero, 1, true);
                checkMapping(m, Memory::ResultIova, &zero, 1, true);
                assert(m.ringCpu() == live[3]->storage && m.resultCpu() == live[4]->storage);
                assert(stage(m) == kIOReturnBusy && allocations == 5);
            }
            assert(live.empty() && completes == 5 && releases == 5);
        }
        physicalBits = 36;
        for (unsigned n = 1; n <= 5; ++n) {
            for (unsigned kind = 0; kind < 3; ++kind) {
                reset();
                if (kind == 0) failAlloc = n;
                if (kind == 1) failPrepare = n;
                if (kind == 2) failFlush = n;
                Memory m;
                assert(stage(m) == (kind == 0 ? kIOReturnNoMemory : kind == 1 ? PrepareError : FlushError));
                hidden(m);
                assert(live.empty() && barriers == 0);
                assert(releases == (kind == 0 ? n - 1 : kind == 1 ? n : 5));
                assert(completes == (kind == 2 ? 5 : n - 1));
                const unsigned before = allocations;
                assert(stage(m) == kIOReturnBusy && allocations == before);
            }
        }
        for (Fault f : {Fault::NullCpu, Fault::MisalignedCpu, Fault::ZeroPa,
                        Fault::MisalignedPa, Fault::ShortSegment, Fault::BeyondLimit,
                        Fault::CrossLimit}) {
            reset(); fault = f; badAt = 1;
            Memory m;
            assert(stage(m) == kIOReturnNoResources);
            hidden(m);
            assert(live.empty() && completes == 1 && releases == 1 && !flushes && !barriers);
        }
        reset();
        {
            PbamAdrenoDmaBuffer b;
            assert(b.create(0, physicalBits) == kIOReturnBadArgument);
            assert(b.create(b.MaxBytes + 1, physicalBits) == kIOReturnBadArgument);
            assert(b.create(4096, 35) == kIOReturnBadArgument);
            assert(b.cleanCPUWrites() == kIOReturnNotReady);
            assert(!allocations && !b.cpu() && !b.physical() && !b.capacity());
            assert(b.create(1, physicalBits) == kIOReturnSuccess);
            assert(b.capacity() == PAGE_MASK + 1);
            assert(b.create(1, physicalBits) == kIOReturnBusy);
            b.release(); b.release();
            assert(!b.cpu() && !b.physical() && !b.capacity());
        }
        assert(live.empty() && releases == 1 && completes == 1);
        reset();
        Memory invalid;
        assert(invalid.stage(nullptr, 0, pfp, sizeof(pfp), physicalBits) == kIOReturnBadArgument);
        assert(invalid.stage(pm4, sizeof(pm4) - 1, pfp, sizeof(pfp), physicalBits) == kIOReturnBadArgument);
        hidden(invalid);
        assert(!allocations);
    }
    if (argc == 3) {
        std::vector<uint8_t> inputs[2];
        for (unsigned i = 0; i < 2; ++i) {
            std::ifstream file(argv[i + 1], std::ios::binary);
            assert(file.good());
            inputs[i] = {std::istreambuf_iterator<char>(file), {}};
            assert(!inputs[i].empty() && inputs[i].size() <= PbamAdrenoDmaBuffer::MaxBytes + 4);
        }
        for (size_t pageMask : {size_t(4095), size_t(16383)}) {
            adrenoTestPageMask = pageMask; physicalBits = 36; reset();
            {
                Memory m;
                assert(m.stage(inputs[0].data(), inputs[0].size(), inputs[1].data(),
                               inputs[1].size(), physicalBits) == kIOReturnSuccess);
                assert(m.pm4Words() == (inputs[0].size() - 4) / 4);
                assert(m.pfpWords() == (inputs[1].size() - 4) / 4);
                checkMapping(m, Memory::Pm4Iova, inputs[0].data() + 4, inputs[0].size() - 4, false);
                checkMapping(m, Memory::PfpIova, inputs[1].data() + 4, inputs[1].size() - 4, false);
                printf("PASS local input host model: page_bytes=%zu pm4_words=%u pfp_words=%u versions=0x%x/0x%x; NO real DMA/GPU execution\n",
                       pageMask + 1, m.pm4Words(), m.pfpWords(), m.pm4Version(), m.pfpVersion());
            }
            assert(live.empty() && completes == 5 && releases == 5);
        }
    }
    puts("PASS host IOKit fault injection: 4/16KiB pages, 32/36/40-bit PA bounds, independent GPU VA walks, stripped payloads, padding/guards, allocation/prepare/cache failure cleanup, hidden stale addresses, balanced lifetime; NO real DMA/GPU execution");
}
