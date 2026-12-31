// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "PbamRpmV0.h"
#include "PbamSmdPacketChannel.h"

// One serialized RPM message-ID namespace over the actual packet owner.
// The service gate is distinct from the backend's brief device-I/O gate.
// The integrator must keep ONE service for all RPM clients, retain the
// reconciled channel lease across faults, and quiesce clients before teardown.
// This class neither establishes mapping/IRQ authority nor opens/resets a
// channel, submits a supply automatically, or proves GPU execution.
class PbamRpmChannel {
public:
    using Packet = PbamSmdPacketChannel;
    using Exchange = PbamRpmV0Exchange;
    using Codec = PbamRpmV0;
    class Gate {
    public:
        virtual ~Gate() = default;
        virtual bool tryEnter() = 0;
        virtual void leave() = 0;
    };
    enum class State { Unconfigured, Ready, Waiting, Complete, Fault };
    enum class Result {
        Ok, Pending, Ack, RemoteError, Stale, Busy, Invalid, StateError,
        TransportError, Malformed, Timeout, ClockError, IdExhausted
    };
    struct Completion {
        Codec::Ack ack{};
        bool valid = false;  // Valid matching ACK; RemoteError still rejects.
    };

    PbamRpmChannel(Packet &packet, Gate &gate) : packet_(packet), gate_(gate) {}
    PbamRpmChannel(const PbamRpmChannel &) = delete;
    PbamRpmChannel &operator=(const PbamRpmChannel &) = delete;

    // Channel must already be opened by its reconciled exclusive owner.
    // Its state is NOT independent proof of that authority. The board's
    // protocol version/first unused ID are integration inputs, not guesses.
    Result configure(unsigned protocolVersion, uint32_t firstId = 1u) {
        Guard guard(gate_);
        if (!guard.entered) return Result::Busy;
        if (state_ != State::Unconfigured) return Result::StateError;
        if (packet_.state() != Packet::State::Open) return Result::Invalid;
        if (exchange_.configure(protocolVersion, firstId) != Exchange::Result::Ok)
            return Result::Invalid;
        state_ = State::Ready;
        return Result::Ok; // Configuration only; no request/ACK exists.
    }

    // All validation precedes packet publication. The service lock spans
    // pending-ID allocation AND the sole send, so clients cannot exchange IDs
    // or interleave the two phases. Pending NEVER means an ACK/supply success.
    Result begin(Codec::Set set, uint32_t resource, uint32_t instance,
                 const Codec::Kvp *kvps, size_t count,
                 uint64_t nowMs, uint32_t timeoutMs) {
        Guard guard(gate_);
        if (!guard.entered) return Result::Busy;
        if (state_ == State::Waiting) return Result::Busy;
        if (state_ != State::Ready && state_ != State::Complete) return Result::StateError;
        const auto started = exchange_.begin(set, resource, instance, kvps, count,
                                              nowMs, timeoutMs);
        if (started == Exchange::Result::Invalid) return Result::Invalid;
        if (started == Exchange::Result::IdExhausted) return fault(Result::IdExhausted);
        if (started == Exchange::Result::ClockError) return fault(Result::ClockError);
        if (started != Exchange::Result::Ok) return fault(Result::StateError);
        completion_ = Completion{};
        state_ = State::Waiting;
        packetResult_ = packet_.send(exchange_.packet(), exchange_.packetBytes(), nowMs);
        if (packetResult_ != Packet::Result::Ok) {
            // Includes no-space/busy: no hidden send queue or retry. Preserve
            // the exact packet result for the owner to reconcile intentionally.
            exchange_.transportFailed();
            return fault(Result::TransportError);
        }
        return Result::Pending;
    }

    // One bounded receive per explicit call; no loop/automatic retry/poller.
    // Complete stale packets are consumed but cannot complete the request.
    // Timeout wins over a late ACK before any further channel access.
    Result poll(uint64_t nowMs, Completion &out) {
        out = Completion{};
        Guard guard(gate_);
        if (!guard.entered) return Result::Busy;
        if (state_ != State::Waiting) return Result::StateError;
        const auto timing = exchange_.poll(nowMs);
        if (timing == Exchange::Result::Timeout) return fault(Result::Timeout);
        if (timing == Exchange::Result::ClockError) return fault(Result::ClockError);
        if (timing != Exchange::Result::Ok) return fault(Result::StateError);
        size_t bytes = 0;
        packetResult_ = packet_.receive(rx_, sizeof(rx_), bytes, nowMs);
        if (packetResult_ == Packet::Result::NoPacket ||
            packetResult_ == Packet::Result::Busy) return Result::Pending;
        if (packetResult_ != Packet::Result::Ok) {
            exchange_.transportFailed();
            return fault(Result::TransportError);
        }
        const auto result = exchange_.receive(rx_, bytes, nowMs);
        if (result == Exchange::Result::Stale) return Result::Stale;
        if (result == Exchange::Result::Malformed) return fault(Result::Malformed);
        if (result != Exchange::Result::Ok && result != Exchange::Result::RemoteError)
            return fault(Result::StateError);
        const auto *ack = exchange_.ack();
        if (!ack) return fault(Result::StateError);
        completion_.ack = *ack;
        completion_.valid = true;
        out = completion_;
        state_ = State::Complete;
        return result == Exchange::Result::Ok ? Result::Ack : Result::RemoteError;
    }

    // Snapshots require the same external service serialization/lifetime rules.
    State state() const { return state_; }
    Result lastFault() const { return fault_; }
    Packet::Result packetResult() const { return packetResult_; }
    uint32_t pendingId() const { return exchange_.pendingId(); }
    Completion completion() const { return completion_; }
private:
    struct Guard {
        Gate &gate;
        bool entered;
        explicit Guard(Gate &g) : gate(g), entered(g.tryEnter()) {}
        ~Guard() { if (entered) gate.leave(); }
        Guard(const Guard &) = delete;
        Guard &operator=(const Guard &) = delete;
    };
    Result fault(Result r) {
        completion_ = Completion{};
        state_ = State::Fault;
        fault_ = r;
        return r;
    }
    Packet &packet_;
    Gate &gate_;
    Exchange exchange_;
    State state_ = State::Unconfigured;
    Result fault_ = Result::StateError;
    Packet::Result packetResult_ = Packet::Result::StateError;
    Completion completion_;
    alignas(4) uint8_t rx_[Codec::MaxPacketBytes] = {};
};
