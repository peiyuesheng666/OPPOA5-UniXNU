// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Bootstrap ARM SMMUv2 stage-1 tables: 39-bit IOVA, 4 KiB granule, L1..L3.
// Descriptor layout reference: OPPO A5 kernel
// 1861890f9c72331083302571733c2c8e1e6d4985, drivers/iommu/io-pgtable-arm.c.
// This builds NEW, CPU-owned tables, never modifies a live context or secure
// tables, and never interprets a CPU pointer as a device/physical address.
// The owner must provide pinned, physically contiguous table memory, verify the
// SMMU capabilities, clean caches and configure the nonsecure context separately.
// No register writes, stream routing, TLB invalidation or GPU execution here.
class PbamAdrenoPageTables {
public:
    static constexpr size_t PageBytes = 4096;
    static constexpr size_t MaxTablePages = 128;
    static constexpr size_t MaxMappingBytes = 64u * 1024u * 1024u;
    static constexpr uint64_t IovaLimit = UINT64_C(1) << 39;
    // AttrIndx 0 is normal noncacheable, matching these leaf descriptors.
    static constexpr uint32_t Mair0 = 0x44u;
    enum class Result { Ok, State, Alignment, Range, NoSpace, Collision, Corrupt };

    PbamAdrenoPageTables() = default;
    PbamAdrenoPageTables(const PbamAdrenoPageTables &) = delete;
    PbamAdrenoPageTables &operator=(const PbamAdrenoPageTables &) = delete;

    Result init(void *memory, size_t bytes, uint64_t physical, unsigned physicalBits) {
        if (pool_ || sealed_) return Result::State;
        if (!memory || (reinterpret_cast<uintptr_t>(memory) & (PageBytes - 1u)) ||
            !physical || (physical & (PageBytes - 1u)) || (bytes & (PageBytes - 1u)))
            return Result::Alignment;
        if (!bytes || bytes / PageBytes > MaxTablePages ||
            (physicalBits != 32u && physicalBits != 36u && physicalBits != 40u))
            return Result::Range;
        const uint64_t limit = UINT64_C(1) << physicalBits;
        if (physical >= limit || bytes > limit - physical) return Result::Range;
        pool_ = static_cast<uint64_t *>(memory);
        poolPhysical_ = physical;
        poolBytes_ = bytes;
        physicalBits_ = physicalBits;
        used_ = 1u;
        memset(pool_, 0, poolBytes_);
        return Result::Ok;
    }

    // A failed range request leaves every table byte and allocation unchanged.
    // Only CPU construction before publication is supported; no live unmapping.
    Result map(uint64_t iova, uint64_t physical, size_t bytes, bool writable) {
        if (!pool_ || sealed_) return Result::State;
        if ((iova | physical | bytes) & (PageBytes - 1u)) return Result::Alignment;
        const uint64_t limit = UINT64_C(1) << physicalBits_;
        if (!bytes || bytes > MaxMappingBytes || !iova || !physical ||
            iova >= IovaLimit || bytes > IovaLimit - iova ||
            physical >= limit || bytes > limit - physical)
            return Result::Range;
        // Device buffers must never expose the page-table allocation itself.
        if (physical < poolPhysical_ + poolBytes_ && poolPhysical_ < physical + bytes)
            return Result::Range;
        const uint64_t end = iova + bytes;
        size_t needed = 0;
        size_t previousMissingL1 = 512u;
        for (uint64_t cursor = iova; cursor < end;) {
            const size_t l1 = (cursor >> 30) & 511u;
            const size_t l2 = (cursor >> 21) & 511u;
            const uint64_t boundary = ((cursor >> 21) + 1u) << 21;
            const uint64_t stop = boundary < end ? boundary : end;
            uint64_t *leaf = nullptr;
            if (!pool_[l1]) {
                if (previousMissingL1 != l1) {
                    ++needed;
                    previousMissingL1 = l1;
                }
                ++needed;
            } else {
                uint64_t *middle = table(pool_[l1]);
                if (!middle) return Result::Corrupt;
                if (!middle[l2]) ++needed;
                else {
                    leaf = table(middle[l2]);
                    if (!leaf) return Result::Corrupt;
                }
            }
            if (needed > poolBytes_ / PageBytes - used_) return Result::NoSpace;
            if (leaf) {
                for (uint64_t a = cursor; a < stop; a += PageBytes)
                    if (leaf[(a >> 12) & 511u]) return Result::Collision;
            }
            cursor = stop;
        }
        // Allocation and collision checks above cover the entire request.
        for (uint64_t cursor = iova; cursor < end; cursor += PageBytes) {
            const size_t l1 = (cursor >> 30) & 511u;
            const size_t l2 = (cursor >> 21) & 511u;
            if (!pool_[l1]) pool_[l1] = allocateTable();
            uint64_t *middle = table(pool_[l1]);
            if (!middle[l2]) middle[l2] = allocateTable();
            uint64_t *leaf = table(middle[l2]);
            // AF, outer-shareable, nG, unprivileged read, XN, MAIR index 0.
            // AP[2]=1 additionally makes ordinary microcode GPU-read-only.
            const uint64_t attributes = 3u | (1u << 6) | (2u << 8) |
                (1u << 10) | (1u << 11) | (UINT64_C(3) << 53) |
                (writable ? 0u : (1u << 7));
            leaf[(cursor >> 12) & 511u] = (physical + (cursor - iova)) | attributes;
        }
        return Result::Ok;
    }

    void seal() { sealed_ = true; }
    uint64_t rootPhysical() const { return pool_ ? poolPhysical_ : 0; }
    size_t usedTablePages() const { return used_; }
    // ARM_64_LPAE_S1 TCR representation, NOT a direct SMMU CB_TCR register
    // value: IPS bits [34:32] require the SMMUv2 TCR2 conversion by its owner.
    uint64_t translationControl() const {
        if (!pool_) return 0;
        const uint64_t ips = physicalBits_ == 32u ? 0u : physicalBits_ == 36u ? 1u : 2u;
        return (ips << 32) | (1u << 23) | (2u << 12) | 25u;
    }

private:
    static constexpr uint64_t AddressMask = UINT64_C(0x0000fffffffff000);
    uint64_t *pool_ = nullptr;
    uint64_t poolPhysical_ = 0;
    size_t poolBytes_ = 0;
    size_t used_ = 0;
    unsigned physicalBits_ = 0;
    bool sealed_ = false;

    uint64_t *table(uint64_t descriptor) const {
        if ((descriptor & ~AddressMask) != 3u) return nullptr;
        const uint64_t physical = descriptor & AddressMask;
        if (physical < poolPhysical_ + PageBytes ||
            physical >= poolPhysical_ + used_ * PageBytes) return nullptr;
        return pool_ + (physical - poolPhysical_) / sizeof(uint64_t);
    }
    uint64_t allocateTable() {
        // init zeroed the entire pool; the preflight reserved capacity.
        return (poolPhysical_ + used_++ * PageBytes) | 3u;
    }
};
