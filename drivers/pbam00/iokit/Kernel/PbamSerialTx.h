// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Zero-initialized storage, one USB consumer. Producers may interrupt each
// other: never wait for an interrupted writer, and never publish half a line.
struct PbamSerialTx {
    static constexpr uint32_t size = 65536u, mask = size - 1u;
    char bytes[size];
    uint32_t head, tail, busy, dropped;

    void write(const char *s, bool single) {
        if (!s || (!single && !*s)) return;
        uint32_t expected = 0;
        if (!__atomic_compare_exchange_n(&busy, &expected, 1u, true,
                                         __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
            __atomic_fetch_add(&dropped, 1u, __ATOMIC_RELAXED);
            return;
        }
        uint32_t pos = __atomic_load_n(&head, __ATOMIC_RELAXED);
        uint32_t space = size - (pos - __atomic_load_n(&tail, __ATOMIC_ACQUIRE));
        do {
            const char c = *s++;
            const bool cr = !single && c == '\n';
            const uint32_t needed = cr ? 2u : 1u;
            if (space < needed) {
                __atomic_fetch_add(&dropped, 1u, __ATOMIC_RELAXED);
                __atomic_store_n(&busy, 0u, __ATOMIC_RELEASE);
                return;
            }
            space -= needed;
            if (cr) bytes[pos++ & mask] = '\r';
            bytes[pos++ & mask] = c;
        } while (!single && *s);
        __atomic_store_n(&head, pos, __ATOMIC_RELEASE);
        __atomic_store_n(&busy, 0u, __ATOMIC_RELEASE);
    }

    uint32_t available() const {
        const uint32_t end = __atomic_load_n(&head, __ATOMIC_ACQUIRE);
        return end - __atomic_load_n(&tail, __ATOMIC_RELAXED);
    }

    uint32_t pop(char *dst, uint32_t capacity) {
        const uint32_t start = __atomic_load_n(&tail, __ATOMIC_RELAXED);
        uint32_t n = available();
        if (n > capacity) n = capacity;
        for (uint32_t i = 0; i < n; i++) dst[i] = bytes[(start + i) & mask];
        if (n) __atomic_store_n(&tail, start + n, __ATOMIC_RELEASE);
        return n;
    }
};
