// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Single-report 20D47 descriptor: ten six-byte records and a count, no prefix.
// Each source owns a zero-initialized instance. SEC TID 1..10 maps to ID 1..10.
struct PbamTouchReport {
    struct Contact {
        uint8_t flags;
        uint16_t x, y;
    } contacts[10];
    uint16_t changed;
    using Sink = void (*)(const uint8_t *);

    static uint16_t scale(uint32_t value, uint32_t limit) {
        return (uint16_t)(((value > limit ? limit : value) * 32767u) / limit);
    }

    void flush(Sink emit) {
        if (!changed) return;
        uint8_t report[61] = {};
        unsigned count = 0;
        for (unsigned i = 0; i < 10; ++i) {
            Contact &c = contacts[i];
            // IOHIDEventDriver stores touch/range history per descriptor
            // transducer, not per reported ID. Keep each TID in one slot.
            uint8_t *p = report + i * 6;
            p[1] = (uint8_t)(i + 1);
            if (!c.flags) continue;
            ++count; // include a lifting contact once
            p[0] = c.flags;
            p[2] = (uint8_t)c.x;
            p[3] = (uint8_t)(c.x >> 8);
            p[4] = (uint8_t)c.y;
            p[5] = (uint8_t)(c.y >> 8);
            if (c.flags == 2) c.flags = 0; // include lift exactly once
        }
        report[60] = (uint8_t)count;
        changed = 0;
        emit(report);
    }

    // The controller lost its contact history (reset or discarded FIFO).
    void releaseAll(Sink emit) {
        flush(emit); // preserve pending press/move/lift order first
        for (unsigned i = 0; i < 10; ++i) {
            if (contacts[i].flags != 3) continue;
            contacts[i].flags = 2;
            changed |= 1u << i;
        }
        flush(emit); // retain already-scaled coordinates; lift each active ID once
    }

    void update(unsigned id, unsigned state, uint32_t x, uint32_t y, Sink emit) {
        if (!id || id > 10 || !state || state > 3) return;
        Contact &c = contacts[id - 1];
        if (state == 3 && c.flags != 3) return; // stray lift
        const unsigned bit = 1u << (id - 1);
        // Don't collapse press, movement and release in one controller FIFO drain.
        if (changed & bit) flush(emit);
        c.flags = state == 3 ? 2 : 3; // Confidence | Tip Switch
        c.x = scale(x, 719);
        c.y = scale(y, 1519);
        changed |= bit;
    }
};
