// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stddef.h>
#include <stdint.h>

// Pure policy for the shared PM8953 S2 / VDD_CX corner request.
// The caller serializes access and owns RPM transport. This class performs no
// I/O and must not be used until the SMD channel and wire protocol are live.
// Policy references: OPPO A5 reference kernel at
// 1861890f9c72331083302571733c2c8e1e6d4985:
// drivers/regulator/rpm-smd-regulator.c (max aggregation of LEVEL),
// include/dt-bindings/regulator/qcom,rpm-smd-regulator.h (discrete levels).
// Recognition of a level is NOT authorization to apply it on this phone.
class PbamRpmS2Votes {
public:
    enum class Client : uint8_t { Cpu, Display, Gpu, Touch, Count };
    enum class Result : uint8_t { Ok, Unconfigured, AlreadyConfigured, InvalidClient, InvalidLevel, InvalidPolicy };
    struct Change { uint32_t previous, current; bool changed; };
    static constexpr size_t ClientCount = static_cast<size_t>(Client::Count);
    static constexpr uint32_t Off = 0;
    static constexpr uint32_t Retention = 16;
    static constexpr uint32_t RetentionPlus = 32;
    static constexpr uint32_t MinSvs = 48;
    static constexpr uint32_t LowSvs = 64;
    static constexpr uint32_t Svs = 128;
    static constexpr uint32_t SvsPlus = 192;
    static constexpr uint32_t Nom = 256;
    static constexpr uint32_t NomPlus = 320;
    static constexpr uint32_t Turbo = 384;
    static constexpr uint32_t TurboNoCpr = 416;

    PbamRpmS2Votes() = default;
    PbamRpmS2Votes(const PbamRpmS2Votes &) = delete;
    PbamRpmS2Votes &operator=(const PbamRpmS2Votes &) = delete;

    // floor is an independently established boot/other-client hold, ceiling is
    // the runtime-validated board limit. Neither is inferred from an empty vote
    // array. Keep the hold until a separate, coordinated ownership transition.
    Result configure(uint32_t floor, uint32_t ceiling) {
        if (configured_) return Result::AlreadyConfigured;
        if (!validLevel(floor) || !validLevel(ceiling) || floor > ceiling)
            return Result::InvalidPolicy;
        floor_ = floor;
        ceiling_ = ceiling;
        configured_ = true;
        return Result::Ok;
    }
    bool configured() const { return configured_; }

    Result set(Client client, uint32_t level, Change &change) {
        if (!configured_) return Result::Unconfigured;
        const size_t index = static_cast<size_t>(client);
        if (index >= ClientCount) return Result::InvalidClient;
        if (!validLevel(level) || level > ceiling_) return Result::InvalidLevel;
        const uint32_t before = aggregate();
        votes_[index] = level;
        const uint32_t after = aggregate();
        change = {before, after, before != after};
        return Result::Ok;
    }

    uint32_t aggregate() const {
        uint32_t result = floor_;
        for (size_t i = 0; i < ClientCount; ++i)
            if (votes_[i] > result) result = votes_[i];
        return result;
    }

    uint32_t vote(Client client) const {
        const size_t index = static_cast<size_t>(client);
        return index < ClientCount ? votes_[index] : Off;
    }

private:
    static bool validLevel(uint32_t level) {
        switch (level) {
        case Off: case Retention: case RetentionPlus: case MinSvs: case LowSvs:
        case Svs: case SvsPlus: case Nom: case NomPlus: case Turbo: case TurboNoCpr:
            return true;
        default:
            return false;
        }
    }
    bool configured_ = false;
    uint32_t floor_ = Off, ceiling_ = Off;
    uint32_t votes_[ClientCount] = {};
};
