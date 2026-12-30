"""Exercise the production selector 73 arm with a small host IOKit shim."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class NotificationMaskTests(unittest.TestCase):
    def test_mask_requests_preserve_registered_callbacks(self):
        source = (ROOT / 'drivers/pbam00/iokit/Kernel/PbamMobileFramebuffer.cpp').read_text()
        begin = source.index('            case 73:')
        end = source.index('            default:', begin)
        arm = source[begin:end]
        harness = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
using IOReturn = uint32_t;
constexpr IOReturn kIOReturnSuccess = 0;
constexpr IOReturn kIOReturnBadArgument = 0xe00002c2;
constexpr IOReturn kIOReturnUnsupported = 0xe00002c7;
void *g_mfb_vbl_lock = nullptr;
void IOLockLock(void *) {}
void IOLockUnlock(void *) {}
struct Args {
    const uint64_t *scalarInput;
    uint32_t scalarInputCount;
    uint32_t scalarOutputCount = 17;
    uint32_t structureOutputSize = 64;
};
struct Client {
    uint8_t m_notif_en[6] = {1, 1, 1, 1, 1, 1};
    IOReturn call(Args *args) {
        switch (73) {
SELECTOR_ARM
        default: assert(false);
        }
        return kIOReturnSuccess;
    }
};
void check(const uint64_t *input, uint32_t count, IOReturn expected) {
    Client client;
    uint8_t before[6];
    memcpy(before, client.m_notif_en, sizeof(before));
    Args args{input, count};
    assert(client.call(&args) == expected);
    assert(args.scalarOutputCount == 0 && args.structureOutputSize == 0);
    assert(memcmp(before, client.m_notif_en, sizeof(before)) == 0);
}
int main() {
    // iOS FrameInfo sends type 3 and a tag mask. It never disables a callback.
    const uint64_t frame_mask[] = {3, 1, 0};
    check(frame_mask, 2, kIOReturnUnsupported);
    const uint64_t no_tags[] = {3, 0};
    check(no_tags, 2, kIOReturnSuccess);
    const uint64_t vsync_mask[] = {5, 1};
    check(vsync_mask, 2, kIOReturnUnsupported);
    const uint64_t bad_type[] = {6, 0};
    check(bad_type, 2, kIOReturnBadArgument);
    const uint64_t wide_type[] = {0x100000003ULL, 0};
    check(wide_type, 2, kIOReturnBadArgument);
    check(nullptr, 2, kIOReturnBadArgument);
    check(nullptr, 0, kIOReturnBadArgument);
    check(frame_mask, 1, kIOReturnBadArgument);
    check(frame_mask, 3, kIOReturnBadArgument);
    for (uint64_t type = 0; type < 6; ++type) {
        const uint64_t empty[] = {type, 0};
        check(empty, 2, kIOReturnSuccess);
    }
    puts("PASS: notification masks, unsupported tags, malformed input, callback preservation");
}
'''.replace('SELECTOR_ARM', arm)
        scratch = Path(os.environ.get('PBAM_TMPDIR', '/root/pbam00-build/.tmp'))
        scratch.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='mfb-notifications-', dir=scratch) as tmp:
            cpp = Path(tmp) / 'notifications.cpp'
            binary = Path(tmp) / 'notifications'
            cpp.write_text(harness)
            subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            str(cpp), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    unittest.main()
