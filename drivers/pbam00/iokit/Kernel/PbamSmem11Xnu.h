// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <libkern/OSAtomic.h>
#include <mach/vm_param.h>
#include "PbamSmem11Capture.h"

extern "C" unsigned long gPhysBase, real_phys_size;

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

    explicit PbamSmem11Xnu(IOSimpleLock &allLocalUsers)
        : capture_(io_), local_(&allLocalUsers) {}
    ~PbamSmem11Xnu() { destroy(); }
    PbamSmem11Xnu(const PbamSmem11Xnu &) = delete;
    PbamSmem11Xnu &operator=(const PbamSmem11Xnu &) = delete;

    IOReturn create(const LockResource &lock, const Region *regions, size_t count) {
        if (attempted_) return kIOReturnBusy;
        uint64_t slot;
        if (PbamSmem11::validateRegions(regions, count) != PbamSmem11::Result::Ok ||
            !PbamSfpbLock<Io>::resolve(lock, slot)) return kIOReturnBadArgument;
        // Check entire CPU pages, not just the requested word/header. Reject
        // unknown RAM bounds rather than create an incompatible cached alias.
        Region lockPage{}, headerPages{};
        if (!pages(slot, 4u, lockPage) ||
            !pages(regions[0].physical, PbamSmem11::HeaderBytes, headerPages) ||
            !contains({lock.physical, lock.bytes}, lockPage) ||
            !contains(regions[0], headerPages) ||
            !gPhysBase || !real_phys_size || real_phys_size > UINT64_MAX - gPhysBase)
            return kIOReturnBadArgument;
        const Region ram{gPhysBase, real_phys_size};
        if (overlaps(lockPage, ram) || overlaps(headerPages, ram))
            return kIOReturnNoResources;
        if (!capture_.bind(lock, regions, count)) return kIOReturnBadArgument;
        attempted_ = true;
        if (!makeMap(headerPages, true, headerDescriptor_, headerMap_) ||
            !makeMap(lockPage, false, lockDescriptor_, lockMap_)) {
            destroy();
            return kIOReturnNoResources;
        }
        io_.primary = regions[0].physical;
        io_.slot = slot;
        io_.header = reinterpret_cast<volatile const uint32_t *>(
            headerMap_->getVirtualAddress() + regions[0].physical - headerPages.physical);
        io_.lock = reinterpret_cast<volatile uint32_t *>(
            lockMap_->getVirtualAddress() + slot - lockPage.physical);
        ready_ = true;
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

    // Owner must quiesce captures first. This only releases CPU mappings; it
    // never writes an inherited/remote lock or changes any SMD/FIFO state.
    void destroy() {
        ready_ = false;
        io_.header = nullptr; io_.lock = nullptr;
        drop(lockMap_, lockDescriptor_);
        drop(headerMap_, headerDescriptor_);
    }
private:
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
    static bool makeMap(const Region &pages, bool readOnly,
                        IOMemoryDescriptor *&descriptor, IOMemoryMap *&mapping) {
        descriptor = IOMemoryDescriptor::withPhysicalAddress(
            pages.physical, pages.bytes, readOnly ? kIODirectionIn : kIODirectionInOut);
        if (!descriptor) return false;
        mapping = descriptor->map(kIOMapInhibitCache | (readOnly ? kIOMapReadOnly : 0));
        if (!mapping) return false;
        const auto address = mapping->getVirtualAddress();
        return address && !(address & 3u) && mapping->getPhysicalAddress() == pages.physical &&
               mapping->getLength() >= pages.bytes && pages.bytes <= UINTPTR_MAX - address;
    }
    static void drop(IOMemoryMap *&mapping, IOMemoryDescriptor *&descriptor) {
        if (mapping) mapping->release();
        if (descriptor) descriptor->release();
        mapping = nullptr; descriptor = nullptr;
    }
    Io io_;
    Capture capture_;
    IOSimpleLock *local_;
    IOMemoryDescriptor *headerDescriptor_ = nullptr, *lockDescriptor_ = nullptr;
    IOMemoryMap *headerMap_ = nullptr, *lockMap_ = nullptr;
    bool attempted_ = false, ready_ = false;
};
