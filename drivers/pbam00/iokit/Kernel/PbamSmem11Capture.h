// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "PbamSfpbLock.h"
#include "PbamSmem11.h"

// Bounded allocator-header capture using the reference S:3 remote-lock ABI.
// Caller first validates/maps/reserves all resources and serializes every local
// lock user. Io read32/write32/barrier follow PbamSfpbLock's device-ordering
// contract, cannot sleep/fault/throw, and operate only on proven mappings.
// Header reads are little-endian words; no channel-table or FIFO payload reads.
// Allocate Snapshot on resident heap storage BEFORE entering the critical
// section: its 8400-byte payload must not live on a kernel thread stack.
// PbamSmem11Xnu supplies the concrete adapter; gpu smem is an explicit caller.
// Holding this lock does not prove SMD table publication or channel ownership.
template <typename Io> class PbamSmem11Capture {
public:
    using Lock = PbamSfpbLock<Io>;
    using Header = PbamSmem11;
    enum class Result { Ok, Invalid, Busy, LostOwnership, Faulted, InvalidHeader };
    class Snapshot {
        friend class PbamSmem11Capture<Io>;
    public:
        void invalidate() { ready_ = false; }
        // Failed captures invalidate even a previously successful view.
        Header::View view() const {
            return ready_ ? Header::View{bytes_, sizeof(bytes_)} : Header::View{nullptr, 0};
        }
    private:
        uint8_t bytes_[Header::HeaderBytes];
        bool ready_ = false;
    };

    explicit PbamSmem11Capture(Io &io) : io_(io), lock_(io) {}
    PbamSmem11Capture(const PbamSmem11Capture &) = delete;
    PbamSmem11Capture &operator=(const PbamSmem11Capture &) = delete;

    bool bind(const typename Lock::Resource &lockResource,
              const Header::Region *regions, size_t count) {
        if (bound_ || Header::validateRegions(regions, count) != Header::Result::Ok)
            return false;
        // The lock MMIO cannot overlap any declared shared-memory resource.
        if (!lockResource.bytes || lockResource.bytes > UINT64_MAX - lockResource.physical)
            return false;
        for (size_t i = 0; i < count; ++i)
            if (lockResource.physical < regions[i].physical + regions[i].bytes &&
                regions[i].physical < lockResource.physical + lockResource.bytes)
                return false;
        if (!lock_.bind(lockResource)) return false;
        for (size_t i = 0; i < count; ++i) regions_[i] = regions[i];
        count_ = count;
        bound_ = true;
        return true;
    }

    Result tryCapture(Snapshot &output) {
        output.ready_ = false;
        headerResult_ = Header::Result::Invalid;
        if (!bound_) return Result::Invalid;
        lockResult_ = lock_.tryAcquire();
        if (lockResult_ == Lock::Result::Faulted) return Result::Faulted;
        if (lockResult_ != Lock::Result::Acquired) return Result::Busy;
        // Exactly 2100 word reads, with no allocation, wait, retry or early
        // return while the lock is held. Only the primary header is accessed.
        for (size_t offset = 0; offset < Header::HeaderBytes; offset += 4u) {
            const uint32_t word = io_.read32(regions_[0].physical + offset);
            for (unsigned byte = 0; byte < 4u; ++byte)
                output.bytes_[offset + byte] = static_cast<uint8_t>(word >> (8u * byte));
        }
        lockResult_ = lock_.release();
        if (lockResult_ != Lock::Result::Released) return Result::LostOwnership;
        headerResult_ = Header::validate({output.bytes_, sizeof(output.bytes_)}, regions_, count_);
        if (headerResult_ != Header::Result::Ok) return Result::InvalidHeader;
        output.ready_ = true;
        return Result::Ok;
    }
    typename Lock::Result lockResult() const { return lockResult_; }
    Header::Result headerResult() const { return headerResult_; }
private:
    Io &io_;
    Lock lock_;
    Header::Region regions_[Header::MaxRegions]{};
    size_t count_ = 0;
    bool bound_ = false;
    typename Lock::Result lockResult_ = Lock::Result::Invalid;
    Header::Result headerResult_ = Header::Result::Invalid;
};
