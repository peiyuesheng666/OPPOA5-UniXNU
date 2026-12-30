// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Original SFPB SMEM-allocation lock primitive. ABI reference:
// LineageOS/android_kernel_xiaomi_msm8953, commit
// 0ac2c6831eabb90d18f49081bc2221a715763e50:
// drivers/hwspinlock/msm_remote_spinlock.c and drivers/soc/qcom/msm_smem.c.
// Caller MUST establish SFPB compatibility, resource/mapping ownership and
// exclusive serialization of ALL local users before calling either I/O method.
// Io must outlive this object. read32/write32 use an already validated mapping
// for the supplied physical slot; barrier() orders/completes device accesses
// and protected memory accesses. There is no mapping or concrete MMIO adapter.
// One attempt is bounded: retries/deadlines belong to the caller, never an IRQ
// spin loop. Every successful acquisition requires explicit release().
// Inherited APPS ownership is not ours; never reset or forcibly unlock it.
template <typename Io> class PbamSfpbLock {
public:
    struct Resource { uint64_t physical, bytes; uint32_t locks; };
    enum class Result {
        Invalid, Acquired, BusyLocal, BusyRemote, AlreadyHeld,
        Released, NotHeld, LostOwnership, Faulted
    };
    static constexpr uint32_t AppsToken = 1u;
    static constexpr uint32_t SmemLockIndex = 3u;

    explicit PbamSfpbLock(Io &io) : io_(io) {}
    PbamSfpbLock(const PbamSfpbLock &) = delete;
    PbamSfpbLock &operator=(const PbamSfpbLock &) = delete;
    PbamSfpbLock(PbamSfpbLock &&) = delete;
    PbamSfpbLock &operator=(PbamSfpbLock &&) = delete;

    // The SFPB ABI divides the resource evenly into qcom,num-locks slots.
    // Lock 3 is the reference SMEM allocation lock, not a channel CID.
    // Output stays unchanged on invalid geometry; this performs no I/O.
    static bool resolve(const Resource &r, uint64_t &output) {
        if (!r.physical || (r.physical & 3u) || !r.bytes ||
            r.bytes > UINT64_MAX - r.physical || r.locks <= SmemLockIndex ||
            r.bytes % r.locks) return false;
        const uint64_t stride = r.bytes / r.locks;
        if (stride < 4u || (stride & 3u)) return false;
        output = r.physical + stride * SmemLockIndex;
        return true;
    }

    // Binding is one-shot so a held/faulted object cannot be reset or retargeted.
    bool bind(const Resource &r) {
        uint64_t slot;
        if (bound_ || !resolve(r, slot)) return false;
        slot_ = slot;
        bound_ = true;
        return true;
    }
    bool held() const { return held_; }
    bool faulted() const { return faulted_; }
    uint64_t physicalSlot() const { return slot_; }

    Result tryAcquire() {
        if (!bound_) return Result::Invalid;
        if (faulted_) return Result::Faulted;
        if (held_) return Result::AlreadyHeld;
        // Token 1 may belong to inherited firmware or another local client.
        // A write/read of 1 must never turn that observation into ownership.
        if (io_.read32(slot_) == AppsToken) return Result::BusyLocal;
        io_.write32(slot_, AppsToken);
        io_.barrier();
        if (io_.read32(slot_) != AppsToken) return Result::BusyRemote;
        io_.barrier();
        held_ = true;
        return Result::Acquired;
    }

    Result release() {
        if (!bound_) return Result::Invalid;
        if (faulted_) return Result::Faulted;
        if (!held_) return Result::NotHeld;
        io_.barrier();
        if (io_.read32(slot_) != AppsToken) {
            // Do not clear a remote owner's lock. Reject future use of this
            // object; snapshots from this critical section are untrustworthy.
            held_ = false;
            faulted_ = true;
            return Result::LostOwnership;
        }
        io_.write32(slot_, 0u);
        io_.barrier();
        held_ = false;
        return Result::Released;
    }
private:
    Io &io_;
    uint64_t slot_ = 0;
    bool bound_ = false, held_ = false, faulted_ = false;
};
