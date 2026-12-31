#include "../../drivers/pbam00/iokit/Kernel/PbamSecTouchStatus.h"
#include <cassert>
#include <cstdio>
#include <cstring>

static uint8_t reports[32][61], commands[16];
static unsigned nr, nc;
static int commandResult;
static void collect(const uint8_t *r) {
    assert(nr < 32 && r[60] > 0 && r[60] <= 10);
    unsigned count = 0;
    for (unsigned slot = 0; slot < 10; ++slot) {
        const uint8_t *p = r + 6 * slot;
        assert(p[1] == slot + 1); // fixed descriptor slot, even when inactive
        if (p[0]) {
            assert(p[0] == 2 || p[0] == 3);
            ++count; // include a lifting contact exactly once
        } else {
            assert(!p[2] && !p[3] && !p[4] && !p[5]);
        }
    }
    assert(count == r[60]);
    memcpy(reports[nr++], r, 61);
}
static int send(uint8_t command) {
    assert(nc < 16);
    commands[nc++] = command;
    return commandResult;
}

static void contact(unsigned frame, unsigned id, uint8_t flags,
                    unsigned x, unsigned y) {
    assert(frame < nr && id >= 1 && id <= 10);
    const uint8_t *p = reports[frame] + 6 * (id - 1);
    assert(p[0] == flags && p[1] == id);
    assert((p[2] | (p[3] << 8)) == PbamTouchReport::scale(x, 719));
    assert((p[4] | (p[5] << 8)) == PbamTouchReport::scale(y, 1519));
}
static void lift(unsigned down, unsigned up, unsigned id,
                 unsigned x, unsigned y) {
    contact(down, id, 3, x, y);
    contact(up, id, 2, x, y);
    unsigned offset = 6 * (id - 1) + 1;
    assert(!memcmp(reports[down] + offset, reports[up] + offset, 5));
}

int main() {
    PbamSecTouchStatus s = {};
    PbamTouchReport fingers = {};
    // The high two status flags are not part of the four-bit status type.
    uint8_t boot[8] = {0xc9, 0, 0x20, 0x12, 0x34, 0x56, 0x78, 0x05};
    fingers.update(10, 1, 333, 777, collect);
    assert(s.handle(boot, fingers, collect, send));
    assert(s.events == 1 && s.boots == 1 && nc == 1 && commands[0] == 0x10);
    assert(s.raw0 == 0xc9002012 && s.raw1 == 0x34567805);
    assert(nr == 2 && reports[0][60] == 1 && reports[1][60] == 1);
    lift(0, 1, 10, 333, 777);
    // A second reset without fingers must not emit duplicate lifts.
    commandResult = -3;
    assert(s.handle(boot, fingers, collect, send));
    assert(nr == 2 && nc == 2 && s.lastResult == -3 && s.boots == 2);
    // Bootloader-mode and unrelated status packets never start sensing.
    boot[2] = 0x10;
    assert(!s.handle(boot, fingers, collect, send));
    boot[0] = 0x05; boot[2] = 0x20;
    assert(!s.handle(boot, fingers, collect, send));
    assert(nc == 2 && s.events == 4);

    uint8_t full[8] = {0x1d, 1, 0, 0, 0, 0, 0, 0};
    fingers.update(1, 1, 12, 34, collect);
    fingers.update(7, 1, 345, 678, collect);
    fingers.flush(collect);
    fingers.update(7, 2, 346, 679, collect);
    assert(s.handle(full, fingers, collect, send));
    assert(nr == 5 && reports[2][60] == 2 && reports[3][60] == 2 && reports[4][60] == 2);
    contact(2, 1, 3, 12, 34);
    contact(2, 7, 3, 345, 678);
    lift(3, 4, 1, 12, 34);
    lift(3, 4, 7, 346, 679); // flush pending movement before FIFO-loss lifts
    assert(s.queueFull == 1 && s.lastCommand == 0x62 && s.lastResult == -3);
    // A failed clear still releases host contacts and records the failure.
    assert(nc == 3 && commands[2] == 0x62);
    commandResult = 0;
    uint8_t palm[8] = {0x09, 2, 0, 0, 0, 0, 0, 0};
    fingers.update(3, 1, 400, 900, collect);
    assert(s.handle(palm, fingers, collect, send));
    assert(s.palms == 1 && s.lastResult == 0 && nc == 4 && nr == 7);
    assert(reports[5][60] == 1 && reports[6][60] == 1);
    lift(5, 6, 3, 400, 900);
    // ESD is observable, without an unreviewed reset command or lost contact.
    uint8_t esd[8] = {0x05, 2, 0, 0, 0, 0, 0, 0};
    fingers.update(5, 1, 500, 1000, collect);
    assert(!s.handle(esd, fingers, collect, send));
    assert(s.esd == 1 && nc == 4 && nr == 7);
    fingers.flush(collect);
    assert(nr == 8 && reports[7][60] == 1);
    contact(7, 5, 3, 500, 1000);
    uint8_t coordinate[8] = {0x44, 0, 0x20, 0, 0, 0, 0, 0};
    unsigned statuses = s.events;
    assert(!s.handle(coordinate, fingers, collect, send));
    assert(s.events == statuses && nc == 4);
    fingers.releaseAll(collect);
    assert(nr == 9 && reports[8][60] == 1);
    lift(7, 8, 5, 500, 1000); // ESD observation did not lose host contact state
    fingers.releaseAll(collect);
    fingers.flush(collect);
    assert(nr == 9 && nc == 4); // no duplicate lifts or extra controller commands
    puts("PASS: SEC status types, APP reset SENSE_ON, FIFO discard lifts, raw bytes, errors, ESD observation");
}
