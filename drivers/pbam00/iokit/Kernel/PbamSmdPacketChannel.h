// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stddef.h>
#include <stdint.h>

// Original bounded RPM packet-channel owner. Protocol reference: OPPO A5
// kernel 1861890f9c72331083302571733c2c8e1e6d4985, drivers/rpmsg/qcom_smd.c.
// No physical addresses, mappings, IRQ registration or automatic caller here.
// A real backend MUST prove exclusive APPS ownership and reconcile inherited
// messages/power state before claimReconciled(); a metadata sample cannot do so.
// Keep this owner/backend resident after a fault until coordinated recovery or
// reboot. Neither destruction nor a replacement object releases that claim.
class PbamSmdPacketChannel {
public:
    static constexpr uint32_t HeaderBytes = 20u;
    static constexpr uint32_t MaxPayloadBytes = 252u; // bounded RPM v0 packets
    static constexpr uint32_t MaxOpenTimeoutMs = 5000u;
    enum class Direction { Tx, Rx };
    enum class Field : unsigned {
        State, Dsr, Cts, Cd, Ri, HeadFlag, TailFlag, StateFlag, BlockRead, Tail, Head
    };
    enum class WireState : uint32_t {
        Closed, Opening, Opened, Flushing, Closing, Reset, ResetOpening
    };
    enum class State { Unconfigured, Closed, Opening, AwaitRemoteOpen, Open, Fault };
    enum class Result {
        Ok, Pending, Busy, Invalid, StateError, InheritedState, IoError,
        NotifyError, Timeout, ClockError, RemoteClosed, Malformed,
        NoSpace, NoPacket, BufferSmall
    };

    class Io {
    public:
        virtual ~Io() = default;
        // One local serialization gate shared by all calls/owners on this edge.
        virtual bool tryEnter() = 0;
        virtual void leave() = 0;
        // A persistent exclusive lease; false is nonmutating. No implicit reset
        // or draining is allowed inside this call. Real proof lives in backend.
        virtual bool claimReconciled() = 0;
        // Exact field-width uncached accesses, little endian. A backend must
        // never widen a byte flag access into adjacent remote-owned fields.
        virtual bool read(Direction, Field, uint32_t &) = 0;
        virtual bool write(Direction, Field, uint32_t) = 0;
        virtual bool readRx(uint32_t offset, void *, size_t) = 0;
        virtual bool writeTx(uint32_t offset, const void *, size_t) = 0;
        virtual void acquire() = 0; // device ordering after remote publication
        virtual void release() = 0; // device ordering before index/notification
        virtual bool notify() = 0; // exact validated edge resource, no RMW
    };

    explicit PbamSmdPacketChannel(Io &io) : io_(io) {}
    PbamSmdPacketChannel(const PbamSmdPacketChannel &) = delete;
    PbamSmdPacketChannel &operator=(const PbamSmdPacketChannel &) = delete;

    static uint32_t directionBytes(bool wordFlags) { return wordFlags ? 44u : 20u; }
    static uint32_t fieldBytes(Field f, bool wordFlags) {
        return !wordFlags && f >= Field::Dsr && f <= Field::BlockRead ? 1u : 4u;
    }
    static uint32_t fieldOffset(Direction d, Field f, bool wordFlags) {
        uint32_t offset;
        if (f == Field::State) offset = 0u;
        else if (f == Field::Tail) offset = wordFlags ? 36u : 12u;
        else if (f == Field::Head) offset = wordFlags ? 40u : 16u;
        else offset = wordFlags ? 4u * static_cast<unsigned>(f) :
                                  3u + static_cast<unsigned>(f);
        return (d == Direction::Rx ? directionBytes(wordFlags) : 0u) + offset;
    }

    // Geometry is an input from verified resources, not mapping permission.
    Result configure(uint32_t bytesPerDirection, bool wordFlags) {
        Guard guard(io_);
        if (!guard.entered) return Result::Busy;
        if (state_ != State::Unconfigured) return Result::StateError;
        if (bytesPerDirection <= HeaderBytes + 1u ||
            bytesPerDirection > 0x80000000u ||
            (bytesPerDirection & (bytesPerDirection - 1u))) return Result::Invalid;
        fifoBytes_ = bytesPerDirection;
        wordFlags_ = wordFlags;
        state_ = State::Closed;
        return Result::Ok;
    }

    // No reset shortcut: require CLOSED local state, zero/drained indices and
    // CLOSED/OPENING remote state after the backend's ownership reconciliation.
    Result open(uint64_t nowMs, uint32_t timeoutMs) {
        Guard guard(io_);
        if (!guard.entered) return Result::Busy;
        if (state_ != State::Closed) return Result::StateError;
        if (!timeoutMs || timeoutMs > MaxOpenTimeoutMs ||
            nowMs > UINT64_MAX - timeoutMs) return Result::Invalid;
        if (!io_.claimReconciled()) return Result::Busy;
        uint32_t local, remote;
        if (!readStates(local, remote)) return fault(Result::IoError);
        Indices i;
        Result r = indices(i);
        if (r != Result::Ok) return fault(r);
        if (local != uint32_t(WireState::Closed) ||
            (remote != uint32_t(WireState::Closed) && remote != uint32_t(WireState::Opening)) ||
            i.txHead || i.txTail || i.rxHead || i.rxTail) return fault(Result::InheritedState);
        lastMs_ = nowMs;
        deadlineMs_ = nowMs + timeoutMs;
        haveClock_ = true;
        // Initialize only APPS-owned signal flags after reconciliation. This
        // is not a reset: no remote state/index, TX head or RX tail is changed.
        if (!io_.write(Direction::Tx, Field::Ri, 0u) ||
            !io_.write(Direction::Tx, Field::HeadFlag, 0u) ||
            !io_.write(Direction::Tx, Field::TailFlag, 0u) ||
            !io_.write(Direction::Tx, Field::BlockRead, 1u)) return fault(Result::IoError);
        r = publishState(WireState::Opening);
        if (r != Result::Ok) return fault(r);
        state_ = State::Opening;
        return Result::Pending;
    }

    Result poll(uint64_t nowMs) {
        Guard guard(io_);
        return guard.entered ? pollLocked(nowMs) : Result::Busy;
    }

    // Ok means only one complete packet was published/notified, NOT an RPM ACK
    // or a successful supply/GPU operation. No retry after ambiguous failure.
    Result send(const void *packet, size_t bytes, uint64_t nowMs) {
        Guard guard(io_);
        if (!guard.entered) return Result::Busy;
        if (!validBuffer(packet, bytes) || !bytes || bytes > MaxPayloadBytes ||
            (wordFlags_ && (bytes & 3u))) return Result::Invalid;
        Result r = pollLocked(nowMs);
        if (r != Result::Ok) return r;
        const uint32_t total = HeaderBytes + uint32_t(bytes);
        if (total >= fifoBytes_) return Result::Invalid;
        Indices i;
        r = indices(i);
        if (r != Result::Ok) return fault(r);
        if (!ownIndices(i)) return fault(Result::InheritedState);
        const uint32_t mask = fifoBytes_ - 1u;
        const uint32_t free = mask - ((i.txHead - i.txTail) & mask);
        if (free < total) return Result::NoSpace;
        io_.acquire();
        uint32_t header[5] = {}; // byte encoding also works on a big-endian host
        put(reinterpret_cast<uint8_t *>(header), uint32_t(bytes));
        if (!copyTx(i.txHead, header, HeaderBytes) ||
            !copyTx((i.txHead + HeaderBytes) & mask, packet, bytes)) return fault(Result::IoError);
        r = stillOpen(); // don't publish after an observed reset/closure
        if (r != Result::Ok) return fault(r);
        io_.release();
        const uint32_t head = (i.txHead + total) & mask;
        if (!io_.write(Direction::Tx, Field::TailFlag, 0u) ||
            !io_.write(Direction::Tx, Field::Head, head) ||
            !io_.write(Direction::Tx, Field::HeadFlag, 1u)) return fault(Result::IoError);
        txHead_ = head;
        io_.release();
        if (!io_.notify()) return fault(Result::NotifyError);
        return Result::Ok;
    }

    // Peek the complete packet before moving RX tail. With bounded packets
    // strictly smaller than the ring, partial publication cannot deadlock the
    // sender. A short header/body leaves tail and caller output untouched.
    // Output is published only after tail/flags/required notification succeed.
    Result receive(void *output, size_t capacity, size_t &bytes, uint64_t nowMs) {
        bytes = 0;
        Guard guard(io_);
        if (!guard.entered) return Result::Busy;
        if (!validBuffer(output, capacity) || !capacity) return Result::Invalid;
        Result r = pollLocked(nowMs);
        if (r != Result::Ok) return r;
        // Acknowledge the observed indication before sampling remote head.
        // Clearing after the copy could erase a NEW publication's fHEAD.
        // Match the fixed board reference's channel interrupt ordering.
        // Only our persistent reconciled owner can reach this write; it
        // neither consumes a partial packet nor proves whole-edge IRQ ACK.
        if (!io_.write(Direction::Rx, Field::HeadFlag, 0u)) return fault(Result::IoError);
        io_.release();
        Indices i;
        r = indices(i);
        if (r != Result::Ok) return fault(r);
        if (!ownIndices(i)) return fault(Result::InheritedState);
        const uint32_t mask = fifoBytes_ - 1u;
        const uint32_t available = (i.rxHead - i.rxTail) & mask;
        if (available < HeaderBytes) return Result::NoPacket;
        io_.acquire();
        uint32_t header[5] = {};
        if (!copyRx(i.rxTail, header, HeaderBytes)) return fault(Result::IoError);
        const uint32_t payload = little(reinterpret_cast<const uint8_t *>(header));
        if (!payload || payload > MaxPayloadBytes ||
            (wordFlags_ && (payload & 3u)) || HeaderBytes + payload >= fifoBytes_)
            return fault(Result::Malformed);
        if (available < HeaderBytes + payload) return Result::NoPacket;
        if (capacity < payload) return Result::BufferSmall;
        if (!copyRx((i.rxTail + HeaderBytes) & mask, scratch_, payload)) return fault(Result::IoError);
        r = stillOpen();
        if (r != Result::Ok) return fault(r);
        uint32_t blockRead;
        if (!io_.read(Direction::Rx, Field::BlockRead, blockRead)) return fault(Result::IoError);
        if (blockRead > 1u) return fault(Result::Malformed);
        const uint32_t tail = (i.rxTail + HeaderBytes + payload) & mask;
        io_.release();
        if (!io_.write(Direction::Rx, Field::Tail, tail) ||
            !io_.write(Direction::Tx, Field::TailFlag, 1u)) return fault(Result::IoError);
        rxTail_ = tail;
        io_.release();
        if (!blockRead && !io_.notify()) return fault(Result::NotifyError);
        uint8_t *out = static_cast<uint8_t *>(output);
        for (size_t n = 0; n < payload; ++n) out[n] = scratch_[n];
        bytes = payload;
        return Result::Ok;
    }

    // Snapshot getters require the same caller serialization/lifetime rules.
    State state() const { return state_; }
    Result lastFault() const { return fault_; }

private:
    struct Guard {
        Io &io;
        bool entered;
        explicit Guard(Io &i) : io(i), entered(i.tryEnter()) {}
        ~Guard() { if (entered) io.leave(); }
        Guard(const Guard &) = delete;
        Guard &operator=(const Guard &) = delete;
    };
    struct Indices { uint32_t txHead, txTail, rxHead, rxTail; };
    static bool validBuffer(const void *p, size_t n) {
        return p && reinterpret_cast<uintptr_t>(p) <= UINTPTR_MAX - n;
    }
    static uint32_t little(const uint8_t *p) {
        return uint32_t(p[0]) | uint32_t(p[1]) << 8u |
               uint32_t(p[2]) << 16u | uint32_t(p[3]) << 24u;
    }
    static void put(uint8_t *p, uint32_t v) {
        for (unsigned i = 0; i < 4u; ++i) p[i] = uint8_t(v >> (8u * i));
    }
    bool readStates(uint32_t &local, uint32_t &remote) {
        if (!io_.read(Direction::Tx, Field::State, local) ||
            !io_.read(Direction::Rx, Field::State, remote)) return false;
        io_.acquire();
        return true;
    }
    Result stillOpen() {
        uint32_t local, remote;
        if (!readStates(local, remote)) return Result::IoError;
        if (local > uint32_t(WireState::ResetOpening) || remote > uint32_t(WireState::ResetOpening))
            return Result::Malformed;
        if (local != uint32_t(WireState::Opened)) return Result::InheritedState;
        return remote == uint32_t(WireState::Opened) ? Result::Ok : Result::RemoteClosed;
    }
    Result indices(Indices &i) {
        if (!io_.read(Direction::Tx, Field::Head, i.txHead) ||
            !io_.read(Direction::Tx, Field::Tail, i.txTail) ||
            !io_.read(Direction::Rx, Field::Head, i.rxHead) ||
            !io_.read(Direction::Rx, Field::Tail, i.rxTail)) return Result::IoError;
        if (i.txHead >= fifoBytes_ || i.txTail >= fifoBytes_ ||
            i.rxHead >= fifoBytes_ || i.rxTail >= fifoBytes_ ||
            (wordFlags_ && ((i.txHead | i.txTail | i.rxHead | i.rxTail) & 3u))) return Result::Malformed;
        return Result::Ok;
    }
    bool ownIndices(const Indices &i) const { return i.txHead == txHead_ && i.rxTail == rxTail_; }
    Result publishState(WireState s) {
        const uint32_t flag = s == WireState::Opened ? 1u : 0u;
        if (!io_.write(Direction::Tx, Field::Dsr, flag) ||
            !io_.write(Direction::Tx, Field::Cts, flag) ||
            !io_.write(Direction::Tx, Field::Cd, flag)) return Result::IoError;
        io_.release();
        if (!io_.write(Direction::Tx, Field::State, uint32_t(s)) ||
            !io_.write(Direction::Tx, Field::StateFlag, 1u)) return Result::IoError;
        io_.release();
        return io_.notify() ? Result::Ok : Result::NotifyError;
    }
    Result pollLocked(uint64_t nowMs) {
        if (state_ != State::Opening && state_ != State::AwaitRemoteOpen && state_ != State::Open)
            return Result::StateError;
        if (haveClock_ && nowMs < lastMs_) return fault(Result::ClockError);
        lastMs_ = nowMs;
        if (state_ != State::Open && nowMs >= deadlineMs_) return fault(Result::Timeout);
        uint32_t local, remote;
        if (!readStates(local, remote)) return fault(Result::IoError);
        if (local > uint32_t(WireState::ResetOpening) || remote > uint32_t(WireState::ResetOpening))
            return fault(Result::Malformed);
        const uint32_t expected = state_ == State::Opening ? uint32_t(WireState::Opening) : uint32_t(WireState::Opened);
        if (local != expected) return fault(Result::InheritedState);
        // The owned receiver acknowledges the observed state flag, as in the
        // reference interrupt path. Metadata discovery must never do this.
        if (!io_.write(Direction::Rx, Field::StateFlag, 0u)) return fault(Result::IoError);
        io_.release();
        if (state_ == State::Open)
            return remote == uint32_t(WireState::Opened) ? Result::Ok : fault(Result::RemoteClosed);
        if (state_ == State::Opening && remote == uint32_t(WireState::Closed)) return Result::Pending;
        if (remote != uint32_t(WireState::Opening) && remote != uint32_t(WireState::Opened))
            return fault(Result::RemoteClosed);
        if (state_ == State::Opening) {
            const Result r = publishState(WireState::Opened);
            if (r != Result::Ok) return fault(r);
            state_ = State::AwaitRemoteOpen;
            return Result::Pending; // independently observe remote after notification
        }
        if (remote == uint32_t(WireState::Opening)) return Result::Pending;
        state_ = State::Open;
        return Result::Ok;
    }
    bool copyTx(uint32_t offset, const void *buffer, size_t n) {
        const size_t first = n < fifoBytes_ - offset ? n : fifoBytes_ - offset;
        if (!io_.writeTx(offset, buffer, first)) return false;
        return first == n || io_.writeTx(0u, static_cast<const uint8_t *>(buffer) + first, n - first);
    }
    bool copyRx(uint32_t offset, void *buffer, size_t n) {
        const size_t first = n < fifoBytes_ - offset ? n : fifoBytes_ - offset;
        if (!io_.readRx(offset, buffer, first)) return false;
        return first == n || io_.readRx(0u, static_cast<uint8_t *>(buffer) + first, n - first);
    }
    Result fault(Result r) { state_ = State::Fault; fault_ = r; return r; }
    Io &io_;
    State state_ = State::Unconfigured;
    Result fault_ = Result::Ok;
    uint32_t fifoBytes_ = 0, txHead_ = 0, rxTail_ = 0;
    bool wordFlags_ = false, haveClock_ = false;
    uint64_t lastMs_ = 0, deadlineMs_ = 0;
    alignas(4) uint8_t scratch_[MaxPayloadBytes] = {};
};
