// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <libkern/OSAtomic.h>
#include <mach/vm_param.h>
#include "PbamSmem11Capture.h"

extern "C" unsigned long gPhysBase, real_phys_size;
// Core checks the active reservation, VM eligibility and existing linear/physmap
// aliases of each full CPU page. An address declaration alone is not proof.
extern "C" int pbam_smem_reserved_pages(uint64_t start, uint64_t length);

// Concrete XNU mapping and local serialization for allocator-header capture.
// create/destroy run on the sole owner's sleepable thread, with no captures
// in flight. The supplied lock MUST serialize every APPS S:3 client, including
// other instances; it outlives this object. Call only after validating the
// current PBAM00 resource tree and SFPB compatibility. Mapping proves neither
// channel ownership nor permission to change SMD/RPM state. No automatic caller.
class PbamSmem11Xnu {
    struct Io {
        uint64_t primary = 0, slot = 0;
        volatile const uint32_t *header = nullptr;
        volatile uint32_t *lock = nullptr;
        uint32_t read32(uint64_t p) {
            return p == slot ? *lock : header[(p - primary) / 4u];
        }
        void write32(uint64_t, uint32_t value) { *lock = value; }
        void barrier() { OSSynchronizeIO(); }
    };
    using Capture = PbamSmem11Capture<Io>;
public:
    using Snapshot = Capture::Snapshot;
    using Region = PbamSmem11::Region;
    using LockResource = PbamSfpbLock<Io>::Resource;
    enum class Result { Ok, NotReady, LocalBusy, RemoteBusy,
                        LostOwnership, Faulted, InvalidHeader };

    // Mapping diagnostics only: no reads of SMEM, SFPB or mapped contents.
    // Retained through teardown and a rejected repeat create so a sticky
    // failure can be explained by both USB commands until reboot.
    enum class CreateStage {
        NotAttempted, InvalidResources, InvalidPages, InvalidRam,
        LockRamAlias, HeaderRamAlias, CaptureBind,
        HeaderDescriptor, HeaderMap, HeaderGeometry,
        LockDescriptor, LockMap, LockGeometry, Ready
    };
    struct CreateDiagnostic {
        CreateStage stage = CreateStage::NotAttempted;
        Region headerPages{}, lockPage{}, ram{};
    };
    const CreateDiagnostic &createDiagnostic() const { return diagnostic_; }
    const char *createStageName() const {
        switch (diagnostic_.stage) {
        case CreateStage::InvalidResources: return "invalid_resources";
        case CreateStage::InvalidPages: return "invalid_pages";
        case CreateStage::InvalidRam: return "invalid_ram";
        case CreateStage::LockRamAlias: return "lock_ram_alias";
        case CreateStage::HeaderRamAlias: return "header_ram_alias";
        case CreateStage::CaptureBind: return "capture_bind";
        case CreateStage::HeaderDescriptor: return "header_descriptor";
        case CreateStage::HeaderMap: return "header_map";
        case CreateStage::HeaderGeometry: return "header_geometry";
        case CreateStage::LockDescriptor: return "lock_descriptor";
        case CreateStage::LockMap: return "lock_map";
        case CreateStage::LockGeometry: return "lock_geometry";
        case CreateStage::Ready: return "ready";
        default: return "not_attempted";
        }
    }

    // Heap-only scratch for an explicit diagnostic, never a kernel stack local.
    // Two identical observations do NOT prove atomic publication or ownership.
    struct DiscoveryScratch {
        Snapshot before, after;
        uint8_t tables[2][2][PbamSmem11::TableBytes];
        uint8_t info[2][88];
    };
    struct Direction {
        uint32_t state = 0, flags = 0, tail = 0, head = 0;
    };
    struct Discovery {
        PbamSmem11::Channel channel{};
        Direction tx{}, rx{};
    };
    enum class DiscoveryResult {
        Ok, NotReady, CaptureFailed, InvalidAllocation, NotFound,
        InvalidChannel, MappingFailed, Changing, InvalidInfo
    };

    explicit PbamSmem11Xnu(IOSimpleLock &allLocalUsers)
        : capture_(io_), local_(&allLocalUsers) {}
    ~PbamSmem11Xnu() { destroy(); }
    PbamSmem11Xnu(const PbamSmem11Xnu &) = delete;
    PbamSmem11Xnu &operator=(const PbamSmem11Xnu &) = delete;

    IOReturn create(const LockResource &lock, const Region *regions, size_t count) {
        if (attempted_) return kIOReturnBusy;
        diagnostic_ = CreateDiagnostic{};
        uint64_t slot;
        if (PbamSmem11::validateRegions(regions, count) != PbamSmem11::Result::Ok ||
            !PbamSfpbLock<Io>::resolve(lock, slot))
            return failCreate(CreateStage::InvalidResources, kIOReturnBadArgument);
        // Check entire CPU pages, not just the requested word/header. Reject
        // unknown RAM bounds rather than create an incompatible cached alias.
        Region &lockPage = diagnostic_.lockPage;
        Region &headerPages = diagnostic_.headerPages;
        if (!pages(slot, 4u, lockPage) ||
            !pages(regions[0].physical, PbamSmem11::HeaderBytes, headerPages) ||
            !contains({lock.physical, lock.bytes}, lockPage) ||
            !contains(regions[0], headerPages))
            return failCreate(CreateStage::InvalidPages, kIOReturnBadArgument);
        diagnostic_.ram = {gPhysBase, real_phys_size};
        if (!gPhysBase || !real_phys_size || real_phys_size > UINT64_MAX - gPhysBase)
            return failCreate(CreateStage::InvalidRam, kIOReturnBadArgument);
        if (overlaps(lockPage, diagnostic_.ram))
            return failCreate(CreateStage::LockRamAlias, kIOReturnNoResources);
        if (overlaps(headerPages, diagnostic_.ram) && !reservedSmemPages(headerPages))
            return failCreate(CreateStage::HeaderRamAlias, kIOReturnNoResources);
        if (!capture_.bind(lock, regions, count))
            return failCreate(CreateStage::CaptureBind, kIOReturnBadArgument);
        attempted_ = true;
        const auto headerResult = makeMap(headerPages, true, headerDescriptor_, headerMap_);
        if (headerResult != MapResult::Ok) {
            destroy();
            return failCreate(mapStage(true, headerResult), kIOReturnNoResources);
        }
        const auto lockResult = makeMap(lockPage, false, lockDescriptor_, lockMap_);
        if (lockResult != MapResult::Ok) {
            destroy();
            return failCreate(mapStage(false, lockResult), kIOReturnNoResources);
        }
        io_.primary = regions[0].physical;
        io_.slot = slot;
        io_.header = reinterpret_cast<volatile const uint32_t *>(
            headerMap_->getVirtualAddress() + regions[0].physical - headerPages.physical);
        io_.lock = reinterpret_cast<volatile uint32_t *>(
            lockMap_->getVirtualAddress() + slot - lockPage.physical);
        for (size_t i = 0; i < count; ++i) regions_[i] = regions[i];
        regionCount_ = count;
        ready_ = true;
        diagnostic_.stage = CreateStage::Ready;
        return kIOReturnSuccess;
    }

    // Each caller owns a separate preallocated resident heap Snapshot. No allocation,
    // sleeping, retry, logging or spinning occurs with IRQs disabled. The
    // remote-lock attempt and 2100 reads are bounded by the capture primitive.
    Result tryCapture(Snapshot &output) {
        output.invalidate();
        if (!ready_) return Result::NotReady;
        const IOInterruptState state = ml_set_interrupts_enabled(false);
        if (!IOSimpleLockTryLock(local_)) {
            ml_set_interrupts_enabled(state);
            return Result::LocalBusy;
        }
        const auto result = capture_.tryCapture(output);
        IOSimpleLockUnlockEnableInterrupt(local_, state);
        switch (result) {
        case Capture::Result::Ok: return Result::Ok;
        case Capture::Result::Busy: return Result::RemoteBusy;
        case Capture::Result::LostOwnership: return Result::LostOwnership;
        case Capture::Result::Faulted: return Result::Faulted;
        case Capture::Result::InvalidHeader: return Result::InvalidHeader;
        default: return Result::NotReady;
        }
    }

    // Sole sleepable USB owner only: no concurrent capture/discovery/destroy on
    // this instance. Mappings are temporary, RO/uncached and metadata-only.
    // S:3 protects the two allocator captures, NOT channel table publication.
    // No FIFO read/map, channel reset, flag/index write, notification or vote.
    // Any failure clears output, including a formerly successful result.
    DiscoveryResult discoverRpm(DiscoveryScratch &scratch, Discovery &output) {
        using H = PbamSmem11;
        using D = DiscoveryResult;
        output = Discovery{};
        if (!ready_) return D::NotReady;
        if (discoveryMapFaulted_) return D::MappingFailed;
        if (tryCapture(scratch.before) != Result::Ok) return D::CaptureFailed;
        H::Span allocations[2]{};
        bool present[2]{};
        ReadMap tables[2], info;
        static constexpr uint32_t ids[] = {13u, 266u};
        H::View views[2]{};
        for (size_t i = 0; i < 2u; ++i) {
            const auto rc = H::lookup(scratch.before.view(), regions_, regionCount_,
                                      ids[i], allocations[i]);
            if (rc == H::Result::Missing) continue;
            if (rc != H::Result::Ok || allocations[i].bytes < H::TableBytes)
                return D::InvalidAllocation;
            present[i] = true;
        }
        if (present[0] && present[1] &&
            overlaps({allocations[0].physical, allocations[0].bytes},
                     {allocations[1].physical, allocations[1].bytes}))
            return D::InvalidAllocation;
        for (size_t i = 0; i < 2u; ++i) {
            if (!present[i]) continue;
            if (!openMetadata(allocations[i], H::TableBytes, tables[i]))
                return D::MappingFailed;
            tables[i].copy(scratch.tables[0][i], H::TableBytes);
            views[i] = {scratch.tables[0][i], H::TableBytes};
        }
        H::Channel channel{};
        const auto found = H::findRpm(scratch.before.view(), regions_, regionCount_,
                                      views, channel);
        if (found == H::Result::NotFound) return D::NotFound;
        if (found != H::Result::Ok) return D::InvalidChannel;
        if (!openMetadata(channel.info, channel.info.bytes, info))
            return D::MappingFailed;
        info.copy(scratch.info[0], channel.info.bytes);
        info.copy(scratch.info[1], channel.info.bytes);
        for (size_t i = 0; i < 2u; ++i) {
            if (!present[i]) continue;
            tables[i].copy(scratch.tables[1][i], H::TableBytes);
            if (!equal(scratch.tables[0][i], scratch.tables[1][i], H::TableBytes))
                return D::Changing;
            views[i] = {scratch.tables[1][i], H::TableBytes};
        }
        if (!equal(scratch.info[0], scratch.info[1], channel.info.bytes))
            return D::Changing;
        if (tryCapture(scratch.after) != Result::Ok) return D::CaptureFailed;
        for (size_t i = 0; i < 2u; ++i) {
            H::Span span{};
            const auto rc = H::lookup(scratch.after.view(), regions_, regionCount_, ids[i], span);
            if (present[i] ? rc != H::Result::Ok || !same(span, allocations[i]) :
                             rc != H::Result::Missing) return D::Changing;
        }
        H::Channel after{};
        if (H::findRpm(scratch.after.view(), regions_, regionCount_, views, after) != H::Result::Ok ||
            after.tableItem != channel.tableItem || after.slot != channel.slot ||
            after.cid != channel.cid || !same(after.info, channel.info) ||
            !same(after.fifo, channel.fifo)) return D::Changing;
        Discovery result;
        result.channel = channel;
        const size_t half = channel.info.bytes / 2u;
        if (!direction(scratch.info[0], channel, result.tx) ||
            !direction(scratch.info[0] + half, channel, result.rx)) return D::InvalidInfo;
        output = result;
        return D::Ok;
    }

    // Owner must quiesce captures first. This only releases CPU mappings; it
    // never writes an inherited/remote lock or changes any SMD/FIFO state.
    void destroy() {
        ready_ = false;
        io_.header = nullptr; io_.lock = nullptr;
        drop(lockMap_, lockDescriptor_);
        drop(headerMap_, headerDescriptor_);
    }
private:
    class ReadMap {
    public:
        ReadMap() = default;
        ~ReadMap() { drop(mapping, descriptor); }
        ReadMap(const ReadMap &) = delete;
        ReadMap &operator=(const ReadMap &) = delete;
        void copy(uint8_t *output, size_t bytes) const {
            // Device barriers order each separated, bounded observation. They
            // are not a substitute for the remote writer's publication ABI.
            OSSynchronizeIO();
            for (size_t offset = 0; offset < bytes; offset += 4u) {
                const uint32_t word = words[offset / 4u];
                for (unsigned b = 0; b < 4u; ++b)
                    output[offset + b] = uint8_t(word >> (8u * b));
            }
            OSSynchronizeIO();
        }
        IOMemoryDescriptor *descriptor = nullptr;
        IOMemoryMap *mapping = nullptr;
        volatile const uint32_t *words = nullptr;
    };
    bool openMetadata(const PbamSmem11::Span &span, size_t bytes, ReadMap &out) {
        Region page{};
        if (span.region >= regionCount_ || !bytes || (bytes & 3u) || bytes > span.bytes ||
            !pages(span.physical, bytes, page) || !contains(regions_[span.region], page) ||
            !gPhysBase || !real_phys_size || real_phys_size > UINT64_MAX - gPhysBase ||
            (overlaps(page, {gPhysBase, real_phys_size}) && !reservedSmemPages(page)) ||
            makeMap(page, true, out.descriptor, out.mapping) != MapResult::Ok) {
            // No repeated mapping attempts after an unexpected mapping failure.
            discoveryMapFaulted_ = true;
            return false;
        }
        out.words = reinterpret_cast<volatile const uint32_t *>(
            out.mapping->getVirtualAddress() + span.physical - page.physical);
        return true;
    }
    static bool equal(const uint8_t *a, const uint8_t *b, size_t n) {
        for (size_t i = 0; i < n; ++i) if (a[i] != b[i]) return false;
        return true;
    }
    static bool same(const PbamSmem11::Span &a, const PbamSmem11::Span &b) {
        return a.physical == b.physical && a.offset == b.offset &&
               a.bytes == b.bytes && a.region == b.region;
    }
    static uint32_t little(const uint8_t *p) {
        return uint32_t(p[0]) | uint32_t(p[1]) << 8u |
               uint32_t(p[2]) << 16u | uint32_t(p[3]) << 24u;
    }
    static bool direction(const uint8_t *p, const PbamSmem11::Channel &channel,
                          Direction &out) {
        out.state = little(p);
        for (size_t i = 0; i < 8u; ++i) {
            const uint32_t flag = channel.wordFlags ? little(p + 4u + i * 4u) : p[4u + i];
            if (flag > 1u) return false;
            out.flags |= flag << i;
        }
        out.tail = little(p + (channel.wordFlags ? 36u : 12u));
        out.head = little(p + (channel.wordFlags ? 40u : 16u));
        return out.state <= 6u && out.tail < channel.fifoBytesPerDirection &&
               out.head < channel.fifoBytesPerDirection &&
               (!channel.wordFlags || !((out.tail | out.head) & 3u));
    }
    static bool reservedSmemPages(const Region &page) {
        // Only the board primary reservation can override the coarse envelope.
        // The SFPB lock, auxiliary bank and arbitrary RAM remain fail-closed.
        return page.physical >= 0x86300000u && page.physical < 0x86400000u &&
               page.bytes <= 0x86400000u - page.physical &&
               pbam_smem_reserved_pages(page.physical, page.bytes);
    }
    static bool overlaps(const Region &a, const Region &b) {
        return a.physical < b.physical + b.bytes && b.physical < a.physical + a.bytes;
    }
    static bool contains(const Region &outer, const Region &inner) {
        return inner.physical >= outer.physical && inner.bytes <= outer.bytes &&
               inner.physical - outer.physical <= outer.bytes - inner.bytes;
    }
    static bool pages(uint64_t start, uint64_t bytes, Region &out) {
        const uint64_t mask = PAGE_MASK;
        if (!start || !bytes || bytes > UINT64_MAX - start ||
            start + bytes > UINT64_MAX - mask) return false;
        const uint64_t base = start & ~mask;
        out = {base, ((start + bytes + mask) & ~mask) - base};
        return out.bytes != 0;
    }
    enum class MapResult { Ok, Descriptor, Mapping, Geometry };
    IOReturn failCreate(CreateStage stage, IOReturn result) {
        diagnostic_.stage = stage;
        return result;
    }
    static CreateStage mapStage(bool header, MapResult result) {
        switch (result) {
        case MapResult::Descriptor:
            return header ? CreateStage::HeaderDescriptor : CreateStage::LockDescriptor;
        case MapResult::Mapping:
            return header ? CreateStage::HeaderMap : CreateStage::LockMap;
        default:
            return header ? CreateStage::HeaderGeometry : CreateStage::LockGeometry;
        }
    }
    static MapResult makeMap(const Region &pages, bool readOnly,
                             IOMemoryDescriptor *&descriptor, IOMemoryMap *&mapping) {
        descriptor = IOMemoryDescriptor::withPhysicalAddress(
            pages.physical, pages.bytes, readOnly ? kIODirectionIn : kIODirectionInOut);
        if (!descriptor) return MapResult::Descriptor;
        mapping = descriptor->map(kIOMapInhibitCache | (readOnly ? kIOMapReadOnly : 0));
        if (!mapping) return MapResult::Mapping;
        const auto address = mapping->getVirtualAddress();
        if (!address || (address & 3u) || mapping->getPhysicalAddress() != pages.physical ||
            mapping->getLength() < pages.bytes || pages.bytes > UINTPTR_MAX - address)
            return MapResult::Geometry;
        return MapResult::Ok;
    }
    static void drop(IOMemoryMap *&mapping, IOMemoryDescriptor *&descriptor) {
        if (mapping) mapping->release();
        if (descriptor) descriptor->release();
        mapping = nullptr; descriptor = nullptr;
    }
    CreateDiagnostic diagnostic_;
    Io io_;
    Capture capture_;
    IOSimpleLock *local_;
    IOMemoryDescriptor *headerDescriptor_ = nullptr, *lockDescriptor_ = nullptr;
    IOMemoryMap *headerMap_ = nullptr, *lockMap_ = nullptr;
    Region regions_[PbamSmem11::MaxRegions]{};
    size_t regionCount_ = 0;
    bool attempted_ = false, ready_ = false, discoveryMapFaulted_ = false;
};
