#include "../../drivers/pbam00/iokit/Kernel/PbamTouchReport.h"
#include <cassert>
#include <cstdio>
#include <cstring>

static uint8_t frames[16][61];
static unsigned n;
static void collect(const uint8_t *r) {
    unsigned ids = 0;
    assert(n < 16 && r[60] > 0 && r[60] <= 10);
    for (unsigned i = 0; i < 10; ++i) {
        const auto *p = r + 6 * i;
        assert(p[1] >= 1 && p[1] <= 10);
        ids |= 1u << p[1];
        if (i < r[60]) assert(p[0] == 2 || p[0] == 3);
        else assert(!p[0] && !p[2] && !p[3] && !p[4] && !p[5]);
    }
    assert(ids == 0x7fe);
    memcpy(frames[n++], r, 61);
}

int main() {
    PbamTouchReport t = {};
    t.update(0, 1, 0, 0, collect);
    t.update(11, 1, 0, 0, collect);
    t.update(1, 0, 0, 0, collect);
    t.update(1, 3, 0, 0, collect);
    t.flush(collect);
    assert(n == 0);
    t.update(1, 1, 0, 0, collect);
    t.update(1, 2, 719, 1519, collect);
    t.update(1, 3, 4095, 4095, collect);
    t.flush(collect);
    t.flush(collect);
    assert(n == 3 && frames[0][0] == 3 && frames[0][1] == 1 && frames[0][60] == 1);
    assert(frames[0][2] == 0 && frames[0][4] == 0);
    assert(frames[1][2] == 255 && frames[1][3] == 127 && frames[1][0] == 3);
    assert(frames[2][4] == 255 && frames[2][5] == 127 && frames[2][0] == 2);
    assert(frames[2][60] == 1);
    t.update(10, 1, 360, 760, collect);
    t.update(2, 1, 100, 100, collect);
    t.flush(collect);
    t.update(2, 3, 100, 100, collect);
    t.flush(collect);
    t.update(10, 2, 360, 600, collect);
    t.flush(collect);
    assert(n == 6 && frames[3][60] == 2 && frames[3][7] == 10);
    assert(frames[4][0] == 2 && frames[4][1] == 2 && frames[4][60] == 2);
    assert(frames[5][1] == 10 && frames[5][60] == 1);
    for (unsigned i = 1; i <= 10; ++i) t.update(i, 1, i, i, collect);
    t.flush(collect);
    assert(n == 7 && frames[6][60] == 10);
    // Reset/queue loss must end all live contacts at their existing HID coordinates.
    t.releaseAll(collect);
    assert(n == 8 && frames[7][60] == 10);
    for (unsigned i = 0; i < 10; ++i) {
        const uint8_t *down = frames[6] + 6 * i;
        const uint8_t *up = frames[7] + 6 * i;
        assert(up[0] == 2 && !memcmp(down + 1, up + 1, 5));
    }
    t.releaseAll(collect);
    t.flush(collect);
    assert(n == 8);

    // Flush an unreported press before its forced lift; never scale HID coordinates twice.
    t.update(4, 1, 201, 891, collect);
    t.releaseAll(collect);
    assert(n == 10 && frames[8][0] == 3 && frames[9][0] == 2);
    assert(frames[8][1] == 4 && !memcmp(frames[8] + 1, frames[9] + 1, 5));
    assert((frames[9][2] | (frames[9][3] << 8)) == PbamTouchReport::scale(201, 719));
    assert((frames[9][4] | (frames[9][5] << 8)) == PbamTouchReport::scale(891, 1519));

    // A pending ordinary lift is emitted once; a different finger still needs a lift.
    t.update(2, 1, 101, 301, collect);
    t.update(9, 1, 601, 1301, collect);
    t.flush(collect);
    t.update(2, 3, 101, 301, collect);
    t.update(9, 2, 602, 1302, collect);
    t.releaseAll(collect);
    assert(n == 13 && frames[11][60] == 2 && frames[12][60] == 1);
    assert(frames[11][0] == 2 && frames[11][1] == 2);
    assert(frames[11][6] == 3 && frames[11][7] == 9);
    assert(frames[12][0] == 2 && frames[12][1] == 9);
    assert(!memcmp(frames[11] + 7, frames[12] + 1, 5));
    t.releaseAll(collect);
    assert(n == 13);
    puts("PASS: IDs, down/move/up, ten contacts, forced lifts preserve ordering and scaled coordinates");
}
