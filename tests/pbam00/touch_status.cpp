#include "../../drivers/pbam00/iokit/Kernel/PbamSecTouchStatus.h"
#include <cassert>
#include <cstdio>
#include <cstring>

static uint8_t reports[32][61], commands[16];
static unsigned nr, nc;
static int commandResult;
static void collect(const uint8_t *r) {
    assert(nr < 32 && r[60] > 0 && r[60] <= 10);
    memcpy(reports[nr++], r, 61);
}
static int send(uint8_t command) {
    assert(nc < 16);
    commands[nc++] = command;
    return commandResult;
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
    assert(nr == 2 && reports[0][0] == 3 && reports[1][0] == 2);
    assert(reports[0][1] == 10 && !memcmp(reports[0] + 1, reports[1] + 1, 5));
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
    assert(nr == 5 && reports[3][0] == 3 && reports[4][0] == 2);
    assert(reports[4][60] == 2 && reports[4][6] == 2);
    assert(!memcmp(reports[3] + 1, reports[4] + 1, 5));
    assert(!memcmp(reports[3] + 7, reports[4] + 7, 5));
    assert(s.queueFull == 1 && s.lastCommand == 0x62 && s.lastResult == -3);
    // A failed clear still releases host contacts and records the failure.
    assert(nc == 3 && commands[2] == 0x62);
    commandResult = 0;
    uint8_t palm[8] = {0x09, 2, 0, 0, 0, 0, 0, 0};
    fingers.update(3, 1, 400, 900, collect);
    assert(s.handle(palm, fingers, collect, send));
    assert(s.palms == 1 && s.lastResult == 0 && nc == 4 && nr == 7);
    assert(reports[5][0] == 3 && reports[6][0] == 2);
    // ESD is observable, without an unreviewed reset command or lost contact.
    uint8_t esd[8] = {0x05, 2, 0, 0, 0, 0, 0, 0};
    fingers.update(5, 1, 500, 1000, collect);
    assert(!s.handle(esd, fingers, collect, send));
    assert(s.esd == 1 && nc == 4 && nr == 7);
    fingers.flush(collect);
    assert(nr == 8 && reports[7][0] == 3);
    uint8_t coordinate[8] = {0x44, 0, 0x20, 0, 0, 0, 0, 0};
    unsigned statuses = s.events;
    assert(!s.handle(coordinate, fingers, collect, send));
    assert(s.events == statuses && nc == 4);
    puts("PASS: SEC status types, APP reset SENSE_ON, FIFO discard lifts, raw bytes, errors, ESD observation");
}
