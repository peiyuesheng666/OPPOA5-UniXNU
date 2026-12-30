// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "PbamTouchReport.h"

// S6D7AT0 sec_trigger_reason protocol, A5 Android reference commit
// 1861890f9c72331083302571733c2c8e1e6d4985 (Samsung/S6D7AT0).
struct PbamSecTouchStatus {
    volatile uint32_t events, boots, palms, queueFull, esd;
    volatile uint32_t raw0, raw1, lastCommand;
    volatile int lastResult;
    using Command = int (*)(uint8_t);

    // Only the FIFO-owning poll thread calls this. True ends this drain after
    // reset or queue discard; the next poll observes the controller afresh.
    bool handle(const uint8_t ev[8], PbamTouchReport &fingers,
                PbamTouchReport::Sink emit, Command send) {
        if ((ev[0] & 3u) != 1u) return false;
        events = events + 1u;
        raw0 = ((uint32_t)ev[0] << 24) | ((uint32_t)ev[1] << 16) |
               ((uint32_t)ev[2] << 8) | ev[3];
        raw1 = ((uint32_t)ev[4] << 24) | ((uint32_t)ev[5] << 16) |
               ((uint32_t)ev[6] << 8) | ev[7];
        unsigned type = (ev[0] >> 2) & 15u;
        if (type == 2u && ev[1] == 0u && ev[2] == 0x20u) {
            boots = boots + 1u;
            fingers.releaseAll(emit);
            lastCommand = 0x10u; // SENSE_ON after application-mode watchdog reset
            lastResult = send((uint8_t)lastCommand);
            return true;
        }
        bool palm = type == 2u && ev[1] == 2u;
        bool full = type == 7u && ev[1] == 1u;
        if (palm || full) {
            if (palm) palms = palms + 1u;
            else queueFull = queueFull + 1u;
            lastCommand = 0x62u; // CLEAR_EVENT_STACK discards possible lift events
            lastResult = send((uint8_t)lastCommand);
            fingers.releaseAll(emit);
            return true;
        }
        if (type == 1u && ev[1] == 2u) {
            esd = esd + 1u; // observe only; electrical reset needs a separate policy
        }
        return false;
    }
};
