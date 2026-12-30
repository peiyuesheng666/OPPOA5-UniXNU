// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stddef.h>
#include <stdint.h>

// Original read-only decoder, following the public SMEM 11 and SMD layouts in
// OPPO A5 kernel 1861890f9c72331083302571733c2c8e1e6d4985:
// drivers/soc/qcom/smem.c and drivers/rpmsg/qcom_smd.c.
// Inputs MUST be stable, caller-owned metadata snapshots, NOT volatile mappings.
// Acquisition still needs the remote lock, barriers, bounded reads and proven
// memory/notification ownership. This class neither maps nor accesses hardware,
// allocates SMEM, changes channel state, nor establishes an RPM transport.
class PbamSmem11 {
public:
    static constexpr size_t ItemCount = 512u;
    static constexpr size_t HeaderBytes = 208u + ItemCount * 16u;
    static constexpr size_t TableBytes = 64u * 32u;
    static constexpr size_t MaxRegions = 4u;
    struct View { const uint8_t *data; size_t bytes; };
    // Region sizes/bases must come from independently verified resources.
    // Region 0 is the primary heap; aux flag bits belong to TOC entries only.
    struct Region { uint64_t physical; uint64_t bytes; };
    struct Span { uint64_t physical; uint32_t offset; uint32_t bytes; size_t region; };
    struct Channel {
        uint32_t tableItem, slot, cid, infoItem, fifoItem;
        Span info, fifo;
        uint32_t fifoBytesPerDirection;
        bool wordFlags;
    };
    enum class Result {
        Ok, Invalid, Unsupported, Uninitialized, Missing, Bounds,
        UnknownRegion, Ambiguous, SnapshotMissing, NotFound, Overlap
    };

    static Result validate(View header, const Region *regions, size_t count) {
        if (!header.data || header.bytes < HeaderBytes || !regions ||
            !count || count > MaxRegions) return Result::Invalid;
        if ((get(header.data + 64u + 7u * 4u) >> 16u) != 11u)
            return Result::Unsupported;
        if (get(header.data + 192u) != 1u || get(header.data + 204u))
            return Result::Uninitialized;
        return validateRegions(regions, count);
    }

    // Validate resource geometry before any header acquisition. This alone
    // establishes neither a mapping nor permission to access the resources.
    static Result validateRegions(const Region *regions, size_t count) {
        if (!regions || !count || count > MaxRegions) return Result::Invalid;
        for (size_t i = 0; i < count; ++i) {
            const Region &r = regions[i];
            if (!r.physical || (r.physical & 3u) || !r.bytes ||
                r.physical > UINT32_MAX || r.bytes > UINT64_MAX - r.physical)
                return Result::Invalid;
            for (size_t j = 0; j < i; ++j)
                if (intersects(r.physical, r.bytes, regions[j].physical, regions[j].bytes))
                    return Result::Overlap;
        }
        if (regions[0].bytes < HeaderBytes) return Result::Bounds;
        return Result::Ok;
    }

    // Dynamic items only. Output is unchanged on failure. No address returned
    // here is a usable mapping or permission to write to that address.
    static Result lookup(View header, const Region *regions, size_t count,
                         uint32_t item, Span &output) {
        const Result valid = validate(header, regions, count);
        if (valid != Result::Ok) return valid;
        if (item < 8u || item >= ItemCount) return Result::Invalid;
        const uint8_t *entry = header.data + 208u + 16u * item;
        if (!get(entry)) return Result::Missing;
        const uint32_t offset = get(entry + 4u), bytes = get(entry + 8u);
        const uint32_t base = get(entry + 12u) & 0xfffffffcu;
        size_t region = 0;
        if (base) {
            for (; region < count && regions[region].physical != base; ++region) {}
            if (region == count) return Result::UnknownRegion;
        }
        const Region &r = regions[region];
        if (!bytes || (bytes & 7u) || (offset & 7u) ||
            offset > r.bytes || bytes > r.bytes - offset ||
            (region == 0u && offset < HeaderBytes)) return Result::Bounds;
        const Span result{r.physical + offset, offset, bytes, region};
        output = result;
        return Result::Ok;
    }

    // tables[0/1] contain bounded snapshots of allocated items 13/266.
    // A missing allocation takes {nullptr,0}; allocated but unavailable tables
    // reject instead of silently selecting a potentially ambiguous channel.
    // Only APPS<->RPM edge 15 and exact packet name rpm_requests are resolved;
    // other processor edges are never followed into info/FIFO allocations.
    static Result findRpm(View header, const Region *regions, size_t count,
                          const View (&tables)[2], Channel &output) {
        static constexpr uint32_t tableIds[2] = {13u, 266u};
        static constexpr uint32_t infoIds[2] = {14u, 138u};
        static constexpr uint32_t fifoIds[2] = {338u, 202u};
        const Result valid = validate(header, regions, count);
        if (valid != Result::Ok) return valid;
        Span allocations[2]{};
        bool present[2]{};
        for (size_t t = 0; t < 2u; ++t) {
            const Result r = lookup(header, regions, count, tableIds[t], allocations[t]);
            if (r == Result::Missing) {
                if (tables[t].data || tables[t].bytes) return Result::Invalid;
                continue;
            }
            if (r != Result::Ok) return r;
            present[t] = true;
            if (allocations[t].bytes < TableBytes) return Result::Bounds;
            if (!tables[t].data || tables[t].bytes < TableBytes)
                return Result::SnapshotMissing;
            if (tables[t].bytes > allocations[t].bytes) return Result::Bounds;
        }
        if (present[0] && present[1] && overlaps(allocations[0], allocations[1]))
            return Result::Overlap;
        bool found = false;
        Channel result{};
        for (size_t t = 0; t < 2u; ++t) {
            if (!present[t]) continue;
            for (uint32_t slot = 0; slot < 64u; ++slot) {
                const uint8_t *entry = tables[t].data + 32u * slot;
                if (!get(entry + 28u) || !rpmName(entry)) continue;
                const uint32_t flags = get(entry + 24u);
                if ((flags & 0xffu) != 15u) continue;
                if (found) return Result::Ambiguous;
                if (!(flags & (1u << 9u)) || (flags & (1u << 8u)))
                    return Result::Unsupported;
                const uint32_t cid = get(entry + 20u);
                if (cid >= 64u) return Result::Bounds;
                result.tableItem = tableIds[t]; result.slot = slot; result.cid = cid;
                result.infoItem = infoIds[t] + cid; result.fifoItem = fifoIds[t] + cid;
                Result r = lookup(header, regions, count, result.infoItem, result.info);
                if (r != Result::Ok) return r;
                r = lookup(header, regions, count, result.fifoItem, result.fifo);
                if (r != Result::Ok) return r;
                if (result.info.bytes != 40u && result.info.bytes != 88u)
                    return Result::Unsupported;
                result.wordFlags = result.info.bytes == 88u;
                const uint32_t half = result.fifo.bytes / 2u;
                if ((result.fifo.bytes & 1u) || half < 32u || (half & (half - 1u)))
                    return Result::Unsupported;
                result.fifoBytesPerDirection = half;
                if (overlaps(result.info, result.fifo)) return Result::Overlap;
                for (size_t other = 0; other < 2u; ++other)
                    if (present[other] && (overlaps(result.info, allocations[other]) ||
                                          overlaps(result.fifo, allocations[other])))
                        return Result::Overlap;
                found = true;
            }
        }
        if (!found) return Result::NotFound;
        output = result;
        return Result::Ok;
    }
private:
    static uint32_t get(const uint8_t *p) {
        return uint32_t(p[0]) | uint32_t(p[1]) << 8u |
               uint32_t(p[2]) << 16u | uint32_t(p[3]) << 24u;
    }
    static bool intersects(uint64_t a, uint64_t an, uint64_t b, uint64_t bn) {
        // All regions and resolved spans were checked for overflow first.
        return a < b + bn && b < a + an;
    }
    static bool overlaps(const Span &a, const Span &b) {
        return intersects(a.physical, a.bytes, b.physical, b.bytes);
    }
    static bool rpmName(const uint8_t *p) {
        static constexpr char name[] = "rpm_requests";
        for (size_t i = 0; i < sizeof(name); ++i)
            if (p[i] != static_cast<uint8_t>(name[i])) return false;
        return true;
    }
};
