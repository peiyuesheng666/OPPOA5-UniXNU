// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "PbamSmem11.h"

// Board-specific little-endian ADT metadata, not Android FDT cells. The values
// below were observed in PBAM00 Recovery's live DT. They constrain the current
// runtime declaration; neither a matching tree nor this decoder grants mapping,
// allocation-lock ownership, channel ownership, or permission to send RPM data.
// Reader.get(path,key,pointer,length) returns immutable property bytes.
class PbamSmemResources {
public:
    struct Config {
        PbamSmem11::Region regions[2]{};
        uint64_t lockPhysical = 0, lockBytes = 0;
        uint32_t locks = 0;
    };
    template <typename Reader> static bool load(Reader &dt, Config &out) {
        out = Config{};  // No old addresses on any rejection path.
        constexpr const char *root = "/pbam00-resources";
        constexpr const char *smem = "/pbam00-resources/smem";
        constexpr const char *sfpb = "/pbam00-resources/sfpb";
        if (!text(dt, "/", "compatible", "qcom,sdm450") ||
            !text(dt, "/chosen", "darwin-board", "pbam00") ||
            !text(dt, root, "compatible", "pbam00,smem-metadata-v1") ||
            !number(dt, root, "soc-id", 338u, 4u) ||
            !text(dt, smem, "compatible", "qcom,smem") ||
            !pair(dt, smem, "primary", 0x86300000u, 0x100000u) ||
            !pair(dt, smem, "auxiliary", 0x60000u, 0x8000u) ||
            !text(dt, sfpb, "compatible", "qcom,ipc-spinlock-sfpb") ||
            !pair(dt, sfpb, "resource", 0x1905000u, 0x8000u) ||
            !number(dt, sfpb, "qcom,num-locks", 8u, 4u) ||
            !number(dt, sfpb, "smem-lock-index", 3u, 4u)) return false;
        out.regions[0] = {0x86300000u, 0x100000u};
        out.regions[1] = {0x60000u, 0x8000u};
        out.lockPhysical = 0x1905000u; out.lockBytes = 0x8000u; out.locks = 8u;
        return true;
    }
    struct RpmConfig {
        Config smem{};
        uint64_t notifyPhysical = 0;
        uint32_t notifyMask = 0, interrupt = 0;
    };
    // Separate opt-in contract. An older metadata-only ADT must never acquire
    // permission to notify RPM just because its SMEM ranges are valid.
    template <typename Reader> static bool loadRpm(Reader &dt, RpmConfig &out) {
        out = RpmConfig{};
        Config smem;
        constexpr const char *rpm = "/pbam00-resources/smd-rpm";
        if (!load(dt, smem) ||
            !text(dt, rpm, "compatible", "pbam00,smd-rpm-v1") ||
            !text(dt, rpm, "channel-name", "rpm_requests") ||
            !number(dt, rpm, "edge", 15u, 4u) ||
            !pair(dt, rpm, "notify-register", 0x0b011008u, 4u) ||
            !number(dt, rpm, "notify-mask", 1u, 4u) ||
            !number(dt, rpm, "gic-intid", 200u, 4u)) return false;
        out.smem = smem;
        out.notifyPhysical = 0x0b011008u;
        out.notifyMask = 1u; out.interrupt = 200u;
        return true;
    }
private:
    static uint64_t little(const uint8_t *p, size_t n) {
        uint64_t v = 0;
        for (size_t i = 0; i < n; ++i) v |= uint64_t(p[i]) << (8u * i);
        return v;
    }
    template <typename Reader, size_t N> static bool text(
        Reader &dt, const char *path, const char *key, const char (&value)[N]) {
        const void *p = nullptr; size_t bytes = 0;
        if (!dt.get(path, key, p, bytes) || !p || bytes != N) return false;
        const auto *b = static_cast<const uint8_t *>(p);
        for (size_t i = 0; i < N; ++i)
            if (b[i] != static_cast<uint8_t>(value[i])) return false;
        return true;
    }
    template <typename Reader> static bool number(
        Reader &dt, const char *path, const char *key, uint64_t value, size_t size) {
        const void *p = nullptr; size_t bytes = 0;
        return dt.get(path, key, p, bytes) && p && bytes == size &&
               little(static_cast<const uint8_t *>(p), size) == value;
    }
    template <typename Reader> static bool pair(
        Reader &dt, const char *path, const char *key, uint64_t base, uint64_t size) {
        const void *p = nullptr; size_t bytes = 0;
        if (!dt.get(path, key, p, bytes) || !p || bytes != 16u) return false;
        const auto *b = static_cast<const uint8_t *>(p);
        return little(b, 8u) == base && little(b + 8u, 8u) == size;
    }
};
