#include "../../drivers/pbam00/iokit/Kernel/PbamAdrenoFirmware.h"
#include <cassert>
#include <cstdio>
#include <cstring>

int main() {
    using Result = PbamAdrenoFirmware::Result;
    PbamAdrenoFirmware fw = {};
    // Synthetic bytes only: the 4-byte container must never reach instruction RAM.
    uint8_t blob[] = {0xde, 0xad, 0xbe, 0xef, 0x34, 0x12, 0x00, 0x01,
                      0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
    assert(fw.parse(blob, sizeof(blob)) == Result::Ok);
    assert(fw.version == 0x01001234 && fw.payloadBytes == 12);
    uint8_t staged[16]; memset(staged, 0xcc, sizeof(staged));
    assert(!fw.copyPayload(staged, 11));
    for (uint8_t v : staged) assert(v == 0xcc);
    assert(fw.copyPayload(staged, sizeof(staged)));
    assert(!memcmp(staged, blob + 4, 12));
    for (unsigned i = 12; i < sizeof(staged); ++i) assert(staged[i] == 0xcc);
    assert(!fw.copyPayload(nullptr, 16));
    // The input may be unaligned; decoding does not cast it to uint32_t*.
    uint8_t shifted[17]; memcpy(shifted + 1, blob, sizeof(blob));
    assert(fw.parse(shifted + 1, sizeof(blob)) == Result::Ok);
    assert(fw.version == 0x01001234);
    // Extended version requires word 3 and uses its middle 12 bits.
    blob[4] = 0x0a; blob[5] = 0x20; blob[6] = 0x43; blob[7] = 0x65;
    blob[12] = 0xff; blob[13] = 0xcf; blob[14] = 0xab; blob[15] = 0xff;
    assert(fw.parse(blob, sizeof(blob)) == Result::Ok);
    assert(fw.version == 0x65432abc);
    const size_t incompleteExtended[] = {8, 12};
    for (size_t length : incompleteExtended) {
        assert(fw.parse(blob, length) == Result::Truncated);
        assert(!fw.payload && !fw.payloadBytes && !fw.version);
        assert(!fw.copyPayload(staged, sizeof(staged)));
    }
    for (size_t length = 0; length < 8; ++length)
        assert(fw.parse(blob, length) == Result::Truncated);
    assert(fw.parse(blob, 13) == Result::UnalignedSize);
    assert(fw.parse(nullptr, 16) == Result::Missing);
    if (sizeof(size_t) > 4) {
        size_t oversized = size_t(UINT32_MAX) * 4u + 8u;
        assert(fw.parse(blob, oversized) == Result::TooLarge);
    }
    puts("PASS synthetic only: header exclusion, little endian, extended version, capacity, truncation, unaligned input, stale-view rejection");
}
