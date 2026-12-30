// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// A506 uses a530_pm4.fw and a530_pfp.fw. Their first little-endian word
// belongs to the file container, not the GPU instruction image. The version
// starts at file word 1; extended versions also use bits 23:12 of word 3.
// Format reference: OPPO A5 kernel 1861890f9c72331083302571733c2c8e1e6d4985,
// adreno-gpulist.h, adreno.c:adreno_get_ucode_version, adreno_a5xx.c:_load_firmware.
// This only prepares CPU bytes. It does not allocate GPU-visible memory,
// authenticate firmware, change power/security state, or execute commands.
struct PbamAdrenoFirmware {
    const uint8_t *payload = nullptr;
    size_t payloadBytes = 0;
    uint32_t version = 0;

    enum class Result { Ok, Missing, Truncated, UnalignedSize, TooLarge };

    static uint32_t readLE(const uint8_t *p) {
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
               ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    }

    Result parse(const void *data, size_t fileBytes) {
        // Never retain a previous successful view after a failed parse.
        payload = nullptr;
        payloadBytes = 0;
        version = 0;
        if (!data) return Result::Missing;
        if (fileBytes < 8u) return Result::Truncated;
        if (fileBytes & 3u) return Result::UnalignedSize;
        if ((fileBytes - 4u) / 4u > UINT32_MAX) return Result::TooLarge;
        const uint8_t *bytes = static_cast<const uint8_t *>(data);
        uint32_t v = readLE(bytes + 4);
        if ((v & 15u) == 10u) {
            if (fileBytes < 16u) return Result::Truncated;
            v = (v & 0xfffff000u) | ((readLE(bytes + 12) >> 12) & 0xfffu);
        }
        payload = bytes + 4;
        payloadBytes = fileBytes - 4u;
        version = v;
        return Result::Ok;
    }

    // The caller owns the lifetime of the input and destination. A separate
    // DMA/SMMU allocator must later supply an actual GPU address; a CPU pointer
    // or physical address must not be silently treated as one.
    bool copyPayload(void *destination, size_t capacity) const {
        if (!payload || !payloadBytes || !destination || capacity < payloadBytes)
            return false;
        memmove(destination, payload, payloadBytes);
        return true;
    }
};
