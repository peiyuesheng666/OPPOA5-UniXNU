// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stddef.h>
#include <stdint.h>

// Original bounded codec for the RPM v0 wire ABI. Protocol references:
// OPPO A5 kernel 1861890f9c72331083302571733c2c8e1e6d4985,
// drivers/rpmsg/rpm-smd.c (v0 headers) and drivers/soc/qcom/smd-rpm.c
// (little-endian TLVs, 4-byte padding and packet size strictly below 256).
// PBAM00 Recovery metadata independently reports rpm_msg_fmt_ver=0,
// rpm_requests edge 15 and smpa:2 / vlvl for pm8953_s2_level.
// This class performs no I/O. It is NOT an SMD channel or a regulator driver.
class PbamRpmV0 {
public:
    static constexpr size_t MaxPacketBytes = 252;
    static constexpr size_t MaxKvpCount = (MaxPacketBytes - 28u) / 12u;
    static constexpr size_t MaxErrorBytes = MaxPacketBytes - 28u;
    static constexpr uint32_t RequestService = 0x00716572u; // req\0
    static constexpr uint32_t MessageIdTag = 0x2367736du;   // msg#
    static constexpr uint32_t ErrorTag = 0x00727265u;       // err\0
    static constexpr uint32_t Smpa = 0x61706d73u;
    static constexpr uint32_t VoltageLevel = 0x6c766c76u;   // vlvl
    static constexpr uint32_t SoftwareEnable = 0x6e657773u; // swen
    enum class Set : uint32_t { Active = 0, Sleep = 1 };
    enum class Result { Ok, Invalid, Malformed, Stale, RemoteError };
    enum class RemoteError { None, Rejected, UnsupportedResource };
    struct Kvp { uint32_t key, value; };
    struct Ack {
        uint32_t id = 0;
        RemoteError error = RemoteError::None;
        size_t errorBytes = 0;
        char text[MaxErrorBytes + 1u] = {};
    };

    // All validation precedes writes. On rejection, the output buffer is intact
    // and written=0. qcom,set=3 in DT is a client mask, NOT a valid wire set.
    static Result request(uint32_t id, Set set, uint32_t resource, uint32_t instance,
                          const Kvp *kvps, size_t count, void *output,
                          size_t capacity, size_t &written) {
        written = 0;
        if (!id || static_cast<uint32_t>(set) > 1u || !resource || !kvps ||
            !count || count > MaxKvpCount || !output) return Result::Invalid;
        const size_t bytes = 28u + 12u * count;
        if (capacity < bytes) return Result::Invalid;
        // Avoid aliasing input that the header or preceding KVP could clobber.
        const uintptr_t src = reinterpret_cast<uintptr_t>(kvps);
        const uintptr_t dst = reinterpret_cast<uintptr_t>(output);
        const size_t sourceBytes = count * sizeof(Kvp);
        if (src > UINTPTR_MAX - sourceBytes || dst > UINTPTR_MAX - bytes ||
            (src < dst + bytes && dst < src + sourceBytes)) return Result::Invalid;
        for (size_t i = 0; i < count; ++i) {
            if (!kvps[i].key) return Result::Invalid;
            for (size_t j = 0; j < i; ++j)
                if (kvps[j].key == kvps[i].key) return Result::Invalid;
        }
        uint8_t *out = static_cast<uint8_t *>(output);
        put(out, RequestService);
        put(out + 4u, static_cast<uint32_t>(bytes - 8u));
        put(out + 8u, id);
        put(out + 12u, static_cast<uint32_t>(set));
        put(out + 16u, resource);
        put(out + 20u, instance);
        put(out + 24u, static_cast<uint32_t>(12u * count));
        for (size_t i = 0; i < count; ++i) {
            put(out + 28u + 12u * i, kvps[i].key);
            put(out + 32u + 12u * i, 4u);
            put(out + 36u + 12u * i, kvps[i].value);
        }
        written = bytes;
        return Result::Ok;
    }

    // Parse one complete SMD packet, never a byte-stream prefix. Ignore stale
    // IDs only after validating the whole packet. No caller-visible Ack is
    // published on malformed or stale input. Unknown/duplicate TLVs reject.
    static Result response(const void *packet, size_t bytes, uint32_t expected,
                           Ack &output) {
        if (!packet || !expected || bytes < 20u || bytes > MaxPacketBytes ||
            (bytes & 3u)) return Result::Malformed;
        const uint8_t *in = static_cast<const uint8_t *>(packet);
        if (get(in) != RequestService || get(in + 4u) != bytes - 8u)
            return Result::Malformed;
        Ack ack;
        bool haveId = false, haveError = false;
        for (size_t cursor = 8u; cursor < bytes;) {
            const size_t left = bytes - cursor;
            if (left < 8u) return Result::Malformed;
            const uint32_t tag = get(in + cursor), size = get(in + cursor + 4u);
            if (!size || size > left - 8u) return Result::Malformed;
            const size_t padded = (static_cast<size_t>(size) + 3u) & ~size_t(3u);
            if (padded > left - 8u) return Result::Malformed;
            const uint8_t *value = in + cursor + 8u;
            if (tag == MessageIdTag) {
                if (haveId || size != 4u) return Result::Malformed;
                ack.id = get(value);
                haveId = true;
            } else if (tag == ErrorTag) {
                if (haveError || size > MaxErrorBytes) return Result::Malformed;
                ack.errorBytes = size;
                for (size_t i = 0; i < size; ++i) ack.text[i] = char(value[i]);
                ack.error = unsupported(value, size) ? RemoteError::UnsupportedResource :
                                                       RemoteError::Rejected;
                haveError = true;
            } else return Result::Malformed;
            cursor += 8u + padded;
        }
        if (!haveId || !ack.id) return Result::Malformed;
        if (ack.id != expected) return Result::Stale;
        output = ack;
        return haveError ? Result::RemoteError : Result::Ok;
    }

private:
    static void put(uint8_t *p, uint32_t v) {
        for (unsigned i = 0; i != 4; ++i) p[i] = uint8_t(v >> (8u * i));
    }
    static uint32_t get(const uint8_t *p) {
        uint32_t v = 0;
        for (unsigned i = 0; i != 4; ++i) v |= uint32_t(p[i]) << (8u * i);
        return v;
    }
    static bool unsupported(const uint8_t *p, size_t bytes) {
        static const char text[] = "resource does not exist";
        if (bytes < sizeof(text) - 1u) return false;
        for (size_t i = 0; i < sizeof(text) - 1u; ++i)
            if (p[i] != uint8_t(text[i])) return false;
        for (size_t i = sizeof(text) - 1u; i < bytes; ++i)
            if (p[i]) return false;
        return true;
    }
};

// One owner must serialize every call on the RPM edge, including other power
// clients. Begin publishes a pending ID before the owner sends the packet.
// Receipt is not a supply-success claim unless an ACK matches that exact ID.
// A timeout, malformed reply, clock regression or send failure permanently
// faults this object: do not resend or construct a replacement until the actual
// channel has been reset/drained and uncertain power state has been reconciled.
class PbamRpmV0Exchange {
public:
    using Codec = PbamRpmV0;
    enum class State { Unconfigured, Idle, Waiting, Complete, Fault };
    enum class Result {
        Ok, Invalid, Busy, StateError, Stale, RemoteError, Malformed,
        Timeout, TransportError, ClockError, IdExhausted
    };
    static constexpr uint32_t MaxTimeoutMs = 5000;
    PbamRpmV0Exchange() = default;
    PbamRpmV0Exchange(const PbamRpmV0Exchange &) = delete;
    PbamRpmV0Exchange &operator=(const PbamRpmV0Exchange &) = delete;

    Result configure(unsigned protocolVersion, uint32_t firstId = 1u) {
        if (state_ != State::Unconfigured) return Result::StateError;
        if (protocolVersion != 0u || !firstId) return Result::Invalid;
        nextId_ = firstId;
        state_ = State::Idle;
        return Result::Ok;
    }
    Result begin(Codec::Set set, uint32_t resource, uint32_t instance,
                 const Codec::Kvp *kvps, size_t count,
                 uint64_t nowMs, uint32_t timeoutMs) {
        if (state_ == State::Waiting) return Result::Busy;
        if (state_ != State::Idle && state_ != State::Complete) return Result::StateError;
        if (!nextId_) return Result::IdExhausted;
        if (!timeoutMs || timeoutMs > MaxTimeoutMs || nowMs > UINT64_MAX - timeoutMs)
            return Result::Invalid;
        if (haveClock_ && nowMs < lastMs_) return fault(Result::ClockError);
        size_t bytes = 0;
        const Codec::Result result = Codec::request(nextId_, set, resource, instance,
                                                   kvps, count, packet_, sizeof(packet_), bytes);
        if (result != Codec::Result::Ok) return Result::Invalid;
        pendingId_ = nextId_++;
        packetBytes_ = bytes;
        ack_ = Codec::Ack{};
        lastMs_ = nowMs;
        haveClock_ = true;
        deadlineMs_ = nowMs + timeoutMs;
        state_ = State::Waiting;
        lastResult_ = Result::Ok;
        return Result::Ok;
    }
    Result poll(uint64_t nowMs) {
        if (state_ != State::Waiting) return Result::StateError;
        if (nowMs < lastMs_) return fault(Result::ClockError);
        lastMs_ = nowMs;
        if (nowMs >= deadlineMs_) return fault(Result::Timeout);
        return Result::Ok;
    }
    Result receive(const void *packet, size_t bytes, uint64_t nowMs) {
        const Result time = poll(nowMs);
        if (time != Result::Ok) return time;
        const Codec::Result result = Codec::response(packet, bytes, pendingId_, ack_);
        if (result == Codec::Result::Stale) return Result::Stale;
        if (result == Codec::Result::Malformed) return fault(Result::Malformed);
        if (result != Codec::Result::Ok && result != Codec::Result::RemoteError)
            return fault(Result::Malformed);
        state_ = State::Complete;
        lastResult_ = result == Codec::Result::Ok ? Result::Ok : Result::RemoteError;
        return lastResult_;
    }
    Result transportFailed() {
        if (state_ != State::Waiting) return Result::StateError;
        return fault(Result::TransportError);
    }
    State state() const { return state_; }
    Result lastResult() const { return lastResult_; }
    uint32_t pendingId() const { return state_ == State::Waiting ? pendingId_ : 0u; }
    // The owner may send this span ONCE after a successful begin, while waiting.
    // It must report a short/failed send through transportFailed(), never retry.
    const uint8_t *packet() const { return state_ == State::Waiting ? packet_ : nullptr; }
    size_t packetBytes() const { return state_ == State::Waiting ? packetBytes_ : 0u; }
    const Codec::Ack *ack() const { return state_ == State::Complete ? &ack_ : nullptr; }
private:
    Result fault(Result result) {
        state_ = State::Fault;
        lastResult_ = result;
        return result;
    }
    State state_ = State::Unconfigured;
    Result lastResult_ = Result::Ok;
    uint32_t nextId_ = 0, pendingId_ = 0;
    uint64_t lastMs_ = 0, deadlineMs_ = 0;
    bool haveClock_ = false;
    uint8_t packet_[Codec::MaxPacketBytes] = {};
    size_t packetBytes_ = 0;
    Codec::Ack ack_;
};
