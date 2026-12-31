// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "PbamSmdPacketChannel.h"

// Exact-width accesses to already-verified uncached mappings, NOT a mapper or
// hardware-ownership proof. No automatic caller. The real authority must hold
// one persistent APPS lease, shared local gate and owned edge/IRQ. Constructing
// or destroying this object must neither grant nor release that lease.
class PbamSmdMappedIo final : public PbamSmdPacketChannel::Io {
public:
    using Channel = PbamSmdPacketChannel;
    using Direction = Channel::Direction;
    using Field = Channel::Field;
    struct View { volatile void *address; size_t bytes; };
    class Authority {
    public:
        virtual ~Authority() = default;
        virtual bool tryEnter() = 0;
        virtual void leave() = 0;
        // False must not mutate the channel. The implementation must reconcile
        // inherited messages and uncertain supply state BEFORE accepting owner.
        // Retain the claim through faults/destruction; no replacement shortcut.
        // Issuance must be one-shot across backend lifetimes: reject a second
        // claim even if a new object reuses the old owner address (ABA).
        virtual bool claimReconciled(const void *owner) = 0;
        virtual bool owns(const void *owner) const = 0;
        virtual void acquire() = 0;
        virtual void release() = 0;
    };

    // Each view denotes EXACT logical bytes. The caller separately validates
    // page-rounded physical mappings/resources, RAM aliases and residency.
    // Numeric virtual-address checks below do not establish those obligations.
    PbamSmdMappedIo(Authority &authority, View info, View fifo, View notification,
                    uint32_t halfBytes, bool wordFlags)
        : authority_(authority), info_(info), fifo_(fifo), notification_(notification),
          halfBytes_(halfBytes), wordFlags_(wordFlags) {
        valid_ = validView(info_) && validView(fifo_) && validView(notification_) &&
            info_.bytes == 2u * Channel::directionBytes(wordFlags_) &&
            halfBytes_ > Channel::HeaderBytes + 1u && halfBytes_ <= 0x80000000u &&
            !(halfBytes_ & (halfBytes_ - 1u)) &&
            uint64_t(fifo_.bytes) == 2u * uint64_t(halfBytes_) &&
            notification_.bytes == 4u &&
            !overlap(info_, fifo_) && !overlap(info_, notification_) &&
            !overlap(fifo_, notification_);
    }
    PbamSmdMappedIo(const PbamSmdMappedIo &) = delete;
    PbamSmdMappedIo &operator=(const PbamSmdMappedIo &) = delete;
    bool valid() const { return valid_; }

    bool tryEnter() override {
        if (!valid_ || !authority_.tryEnter()) return false;
        entered_ = true;
        return true;
    }
    void leave() override {
        if (!entered_) return;
        entered_ = false;
        authority_.leave();
    }
    bool claimReconciled() override {
        if (!entered_) return false;
        if (claimed_) return authority_.owns(this);
        if (!authority_.claimReconciled(this)) return false;
        // A successful claim response alone is insufficient without the
        // authority's retained owner identity. No automatic retry on mismatch.
        claimed_ = true;
        return authority_.owns(this);
    }
    bool read(Direction d, Field f, uint32_t &value) override {
        if (!allowed() || !validField(d, f) || !validBuffer(&value, sizeof(value))) return false;
        volatile uint8_t *p = at(info_, Channel::fieldOffset(d, f, wordFlags_));
        value = Channel::fieldBytes(f, wordFlags_) == 1u ? *p : loadWord(p);
        return true;
    }
    bool write(Direction d, Field f, uint32_t value) override {
        if (!allowed() || !validField(d, f) || !appsOwned(d, f)) return false;
        if (f >= Field::Dsr && f <= Field::BlockRead && value > 1u) return false;
        if (f == Field::State && value > uint32_t(Channel::WireState::ResetOpening)) return false;
        if ((f == Field::Head || f == Field::Tail) &&
            (value >= halfBytes_ || (wordFlags_ && (value & 3u)))) return false;
        volatile uint8_t *p = at(info_, Channel::fieldOffset(d, f, wordFlags_));
        if (Channel::fieldBytes(f, wordFlags_) == 1u) *p = uint8_t(value);
        else storeWord(p, value);
        return true;
    }
    bool readRx(uint32_t offset, void *buffer, size_t bytes) override {
        if (!allowed() || !validTransfer(offset, buffer, bytes)) return false;
        auto *out = static_cast<uint8_t *>(buffer);
        volatile uint8_t *p = at(fifo_, size_t(halfBytes_) + offset);
        if (wordFlags_) {
            for (size_t n = 0; n < bytes; n += 4u) {
                const uint32_t word = loadWord(p + n);
                for (unsigned b = 0; b < 4u; ++b) out[n + b] = uint8_t(word >> (8u * b));
            }
        } else {
            for (size_t n = 0; n < bytes; ++n) out[n] = p[n];
        }
        return true;
    }
    bool writeTx(uint32_t offset, const void *buffer, size_t bytes) override {
        if (!allowed() || !validTransfer(offset, buffer, bytes)) return false;
        const auto *in = static_cast<const uint8_t *>(buffer);
        volatile uint8_t *p = at(fifo_, offset);
        if (wordFlags_) {
            for (size_t n = 0; n < bytes; n += 4u) {
                uint32_t word = 0;
                for (unsigned b = 0; b < 4u; ++b) word |= uint32_t(in[n + b]) << (8u * b);
                storeWord(p + n, word);
            }
        } else {
            for (size_t n = 0; n < bytes; ++n) p[n] = in[n];
        }
        return true;
    }
    void acquire() override { if (allowed()) authority_.acquire(); }
    void release() override { if (allowed()) authority_.release(); }
    // Exact legacy PBAM00 RPM edge mask 1, one word store, never read/modify/write.
    // Resource/IRQ ownership is still an authority obligation, not inferred here.
    bool notify() override {
        if (!allowed()) return false;
        storeWord(at(notification_, 0u), 1u);
        return true;
    }

private:
    bool allowed() const { return valid_ && entered_ && claimed_ && authority_.owns(this); }
    static bool validView(View view) {
        const uintptr_t p = reinterpret_cast<uintptr_t>(view.address);
        return p && !(p & 3u) && view.bytes && p <= UINTPTR_MAX - view.bytes;
    }
    static bool overlap(View a, View b) {
        const uintptr_t x = reinterpret_cast<uintptr_t>(a.address);
        const uintptr_t y = reinterpret_cast<uintptr_t>(b.address);
        return x < y + b.bytes && y < x + a.bytes;
    }
    static volatile uint8_t *at(View view, size_t offset) {
        return static_cast<volatile uint8_t *>(view.address) + offset;
    }
    static bool validField(Direction d, Field f) {
        return (d == Direction::Tx || d == Direction::Rx) && unsigned(f) <= unsigned(Field::Head);
    }
    static bool appsOwned(Direction d, Field f) {
        return d == Direction::Tx ? f != Field::Tail :
            f == Field::Tail || f == Field::HeadFlag || f == Field::StateFlag;
    }
    bool validTransfer(uint32_t offset, const void *buffer, size_t bytes) const {
        return validBuffer(buffer, bytes) && offset < halfBytes_ &&
            bytes <= halfBytes_ - offset && (!wordFlags_ || !((offset | bytes) & 3u));
    }
    bool validBuffer(const void *buffer, size_t bytes) const {
        const uintptr_t p = reinterpret_cast<uintptr_t>(buffer);
        return p && bytes && p <= UINTPTR_MAX - bytes &&
            // A caller buffer must not alias a mapped device region; that could
            // turn a TX copy or RX output into an unauthorized device access.
            !bufferOverlap(p, bytes, info_) && !bufferOverlap(p, bytes, fifo_) &&
            !bufferOverlap(p, bytes, notification_);
    }
    static bool bufferOverlap(uintptr_t p, size_t bytes, View view) {
        const uintptr_t q = reinterpret_cast<uintptr_t>(view.address);
        return p < q + view.bytes && q < p + bytes;
    }
    static uint32_t endian(uint32_t word) {
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
        return __builtin_bswap32(word);
#else
        return word;
#endif
    }
    static uint32_t loadWord(volatile uint8_t *p) {
        return endian(*reinterpret_cast<volatile uint32_t *>(p));
    }
    static void storeWord(volatile uint8_t *p, uint32_t word) {
        *reinterpret_cast<volatile uint32_t *>(p) = endian(word);
    }
    Authority &authority_;
    View info_, fifo_, notification_;
    uint32_t halfBytes_;
    bool wordFlags_, valid_ = false, entered_ = false, claimed_ = false;
};
