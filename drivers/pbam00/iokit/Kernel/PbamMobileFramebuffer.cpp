// PBAM00 native IOMobileFramebuffer / AppleCLCD + IOMobileFramebufferUserClient (v282).
// Attaches IOPlatformDevice "disp0" under IODeviceTree:/arm-io (gIODTPlane) with
// device_type = "display-subsystem" so IOMobileFramebuffer.framework discovers it.
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSIterator.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <libkern/libkern.h>

extern "C" volatile uint64_t pbam_dslot_buf[32];
extern "C" volatile uint32_t pbam_bb_spawns;
extern "C" volatile uint32_t pbam_sb_spawns;
extern "C" volatile uint32_t *g_pbam_fb_ptr;
extern "C" volatile int g_pbam_fb_console_en;
extern "C" void pbam_usb_puts(const char *s);
extern "C" int snprintf(char *str, size_t size, const char *format, ...);

extern "C" {
extern const char pbam_panel_uuid[] = "00000000-0000-0000-0000-000000000001";
volatile uint32_t pbam_mfb_opens = 0;
volatile uint32_t pbam_mfb_calls = 0;
volatile uint32_t pbam_mfb_iosurf_ok = 0;
volatile uint32_t pbam_mfb_dt_ok = 0;
volatile uint32_t pbam_mfb_swap_id = 1;
volatile int pbam_mfb_started = 0;
volatile uint32_t pbam_mfb_begins = 0;
volatile uint32_t pbam_mfb_reg_calls = 0;
volatile uint32_t pbam_mfb_swaps = 0;
volatile uint32_t pbam_mfb_blits = 0;
volatile uint32_t pbam_mfb_last_sid = 0;
volatile uint32_t pbam_mfb_last_w = 0;
volatile uint32_t pbam_mfb_last_h = 0;
volatile uint32_t pbam_mfb_last_fmt = 0;
volatile uint32_t pbam_mfb_last_nz = 0;
volatile uint32_t pbam_mfb_blit_err = 0;
volatile uint32_t pbam_mfb_reg_mask = 0;
volatile uint32_t pbam_mfb_en_mask = 0;
volatile uint32_t pbam_mfb_sel72_cnt = 0;
volatile uint32_t pbam_mfb_vbl_sent = 0;
volatile uint32_t pbam_mfb_vbl_err = 0;
volatile uint64_t pbam_mfb_sel_lo = 0;
volatile uint64_t pbam_mfb_sel_hi = 0;
}

class IOMobileFramebufferUserClient;
static constexpr uint32_t kMaxMfbClients = 32u;
static IOLock *g_mfb_vbl_lock = nullptr;
static IOMobileFramebufferUserClient *g_mfb_clients[kMaxMfbClients];
static volatile int g_mfb_vbl_started = 0;

struct PbamMfbCallRec {
    uint32_t sel;
    uint32_t scInCnt;
    uint32_t stInSz;
    uint32_t stOutSz;
    uint64_t sc0;
    uint64_t sc1;
    uint64_t sc2;
};
static PbamMfbCallRec g_mfb_call_log[16];
static volatile uint32_t g_mfb_call_log_cnt = 0;

extern "C" void pbam_mfb_dump_calls(void) {
    uint32_t n = g_mfb_call_log_cnt;
    if (n > 16u) n = 16u;
    char ln[160];
    snprintf(ln, sizeof(ln), "[MFBCALL] cnt=%u (max 16)\n", n);
    pbam_usb_puts(ln);
    for (uint32_t i = 0; i < n; i++) {
        const PbamMfbCallRec &r = g_mfb_call_log[i];
        snprintf(ln, sizeof(ln),
                 "  [%u] sel=%u scIn=%u stIn=0x%x stOut=0x%x sc=(0x%llx,0x%llx,0x%llx)\n",
                 i, r.sel, r.scInCnt, r.stInSz, r.stOutSz,
                 (unsigned long long)r.sc0,
                 (unsigned long long)r.sc1,
                 (unsigned long long)r.sc2);
        pbam_usb_puts(ln);
    }
}

static OSObject *g_pbam_iosurf_root = nullptr;
static IOLock *g_pbam_blit_lock = nullptr;
static uint32_t g_pbam_row_buf[720];
static uint32_t g_pbam_last_sids[4] = {0, 0, 0, 0};

static uint8_t pbam_mfb_sel_ring[8];
static uint32_t pbam_mfb_sel_idx = 0;
static uint8_t pbam_mfb_first_sels[8];
static uint32_t pbam_mfb_first_cnt = 0;
static uint8_t pbam_mfb_dedup_ring[4];
static uint32_t pbam_mfb_dedup_idx = 0;
static int32_t pbam_mfb_last_sel = -1;

static void pbam_mfb_stamp(void) {
    uint64_t base = pbam_dslot_buf[3] ? pbam_dslot_buf[3] : pbam_dslot_buf[0];
    if (!base) {
        return;
    }
    static const char hx[] = "0123456789abcdef";
    uint32_t op = pbam_mfb_opens;
    uint32_t cl = pbam_mfb_calls;
    uint32_t sr = pbam_mfb_iosurf_ok ? 1u : 0u;
    uint32_t dt = pbam_mfb_dt_ok;
    /* LINE1+24..37 (14 bytes, strictly between "BSD: bsd_do_post - done " and "HB:") */
    uint32_t bb = pbam_bb_spawns > 15u ? 15u : pbam_bb_spawns;
    uint32_t sb = pbam_sb_spawns > 15u ? 15u : pbam_sb_spawns;
    volatile char *b1 = (volatile char *)(uintptr_t)(base + 80 + 24);
    b1[0] = 'M';
    b1[1] = hx[(op >> 4) & 0xf]; b1[2] = hx[op & 0xf];
    b1[3] = '/';
    b1[4] = hx[(cl >> 4) & 0xf]; b1[5] = hx[cl & 0xf];
    b1[6] = 'r'; b1[7] = (char)('0' + sr); b1[8] = hx[dt & 0xf];
    b1[9] = 'B'; b1[10] = hx[bb];
    b1[11] = 'S'; b1[12] = hx[sb];
    b1[13] = ' ';

    if (pbam_mfb_swaps > 0) {
        volatile char *b8 = (volatile char *)(uintptr_t)(base + 640);
        char tmp[45];
        int n = 0;
        if (pbam_mfb_blits > 0) {
            n = snprintf(tmp, sizeof(tmp), "MFB:W%02x B%02x s%x,%x,%x,%x %ux%u n%x",
                         pbam_mfb_swaps & 0xffu,
                         pbam_mfb_blits & 0xffu,
                         g_pbam_last_sids[0] & 0xfffu,
                         g_pbam_last_sids[1] & 0xfffu,
                         g_pbam_last_sids[2] & 0xfffu,
                         g_pbam_last_sids[3] & 0xfffu,
                         pbam_mfb_last_w,
                         pbam_mfb_last_h,
                         pbam_mfb_last_nz & 0xffffffu);
        } else {
            n = snprintf(tmp, sizeof(tmp), "MFB:W%02x B00 s%x,%x,%x,%x e%x %ux%u",
                         pbam_mfb_swaps & 0xffu,
                         g_pbam_last_sids[0] & 0xffu,
                         g_pbam_last_sids[1] & 0xffu,
                         g_pbam_last_sids[2] & 0xffu,
                         g_pbam_last_sids[3] & 0xffu,
                         pbam_mfb_blit_err & 0xfu,
                         pbam_mfb_last_w,
                         pbam_mfb_last_h);
        }
        if (n < 0) n = 0;
        for (int i = 0; i < 44; i++) {
            b8[i] = (i < n && tmp[i]) ? tmp[i] : ' ';
        }
        b8[44] = 0;
    } else if (cl > 0) {
        volatile char *b8 = (volatile char *)(uintptr_t)(base + 640);
        for (int i = 0; i < 45; i++) {
            b8[i] = ' ';
        }
        b8[0] = 'M'; b8[1] = 'F'; b8[2] = 'B'; b8[3] = ':';
        int pos = 4;
        uint32_t fcnt = pbam_mfb_first_cnt < 8u ? pbam_mfb_first_cnt : 8u;
        for (uint32_t i = 0; i < fcnt && pos + 2 < 40; i++) {
            uint8_t s = pbam_mfb_first_sels[i];
            if (i > 0 && pos + 3 < 40) b8[pos++] = ',';
            b8[pos++] = hx[(s >> 4) & 0xf];
            b8[pos++] = hx[s & 0xf];
        }
        if (pos + 1 < 40) b8[pos++] = '|';
        uint32_t dtot = pbam_mfb_dedup_idx;
        uint32_t dcnt = dtot < 4u ? dtot : 4u;
        uint32_t dstart = dtot - dcnt;
        for (uint32_t i = 0; i < dcnt && pos + 2 < 40; i++) {
            uint8_t s = pbam_mfb_dedup_ring[(dstart + i) & 3u];
            if (i > 0 && pos + 3 < 40) b8[pos++] = ',';
            b8[pos++] = hx[(s >> 4) & 0xf];
            b8[pos++] = hx[s & 0xf];
        }
        if (pos + 4 <= 44) {
            uint32_t sw = pbam_mfb_swaps;
            b8[pos++] = ' ';
            b8[pos++] = 'W';
            b8[pos++] = hx[(sw >> 4) & 0xf];
            b8[pos++] = hx[sw & 0xf];
        }
        while (pos < 44) b8[pos++] = ' ';
        b8[44] = 0;
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

extern "C" void pbam_mfb_refresh_badge(void) { pbam_mfb_stamp(); }

static void pbam_mfb_blit_swap(const void *structIn, size_t structInSize) {
    if (!g_pbam_fb_ptr) {
        pbam_mfb_blit_err = 1u;
        return;
    }
    if (!structIn || structInSize < 0x64u) {
        pbam_mfb_blit_err = 2u;
        return;
    }
    uint32_t sids[4] = {0, 0, 0, 0};
    memcpy(sids, (const uint8_t *)structIn + 0x54u, sizeof(sids));
    for (int i = 0; i < 4; i++) {
        g_pbam_last_sids[i] = sids[i];
    }
    if (!g_pbam_iosurf_root) {
        OSDictionary *m = IOService::serviceMatching("IOSurfaceRoot");
        if (m) {
            OSIterator *it = IOService::getMatchingServices(m);
            if (it) {
                OSObject *obj = it->getNextObject();
                if (obj) {
                    obj->retain();
                    g_pbam_iosurf_root = obj;
                    pbam_mfb_iosurf_ok = 1u;
                }
                it->release();
            }
            m->release();
        }
    }
    if (!g_pbam_iosurf_root) {
        pbam_mfb_blit_err = 3u;
        return;
    }
    uint32_t uniq_sids[4] = {0, 0, 0, 0};
    int uniq_cnt = 0;
    for (int i = 0; i < 4; i++) {
        uint32_t s = sids[i];
        if (s == 0) {
            continue;
        }
        bool dup = false;
        for (int j = 0; j < uniq_cnt; j++) {
            if (uniq_sids[j] == s) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            uniq_sids[uniq_cnt++] = s;
        }
    }
    if (uniq_cnt == 0) {
        pbam_mfb_blit_err = 4u;
        return;
    }
    IOLock *slk = *(IOLock * const *)((const uint8_t *)g_pbam_iosurf_root + 0x118u);
    if (!slk) {
        pbam_mfb_blit_err = 5u;
        return;
    }
    OSObject *surfs[4] = {nullptr, nullptr, nullptr, nullptr};
    uint32_t surf_sids[4] = {0, 0, 0, 0};
    int cnt = 0;
    IOLockLock(slk);
    uint32_t cap = *(const uint32_t *)((const uint8_t *)g_pbam_iosurf_root + 0xc8u);
    OSObject * const *arr = *(OSObject * const * const *)((const uint8_t *)g_pbam_iosurf_root + 0xc0u);
    if (arr) {
        for (int i = 0; i < uniq_cnt; i++) {
            uint32_t s = uniq_sids[i];
            if (s > 0 && s < cap && arr[s] != nullptr) {
                if (*(const uint32_t *)((const uint8_t *)arr[s] + 0x0cu) == s) {
                    arr[s]->retain();
                    surfs[cnt] = arr[s];
                    surf_sids[cnt] = s;
                    cnt++;
                }
            }
        }
    }
    IOLockUnlock(slk);
    if (cnt == 0) {
        pbam_mfb_blit_err = 6u;
        return;
    }

    uint32_t total_nz = 0;
    uint32_t last_err = 0;
    int any_ok = 0;
    for (int idx = 0; idx < cnt; idx++) {
        OSObject *surf = surfs[idx];
        uint32_t sid = surf_sids[idx];
        IOMemoryDescriptor *md = *(IOMemoryDescriptor * const *)((const uint8_t *)surf + 0x38u);
        uint32_t w = *(const uint32_t *)((const uint8_t *)surf + 0x90u);
        uint32_t h = *(const uint32_t *)((const uint8_t *)surf + 0x94u);
        uint32_t bpr = *(const uint32_t *)((const uint8_t *)surf + 0x98u);
        uint32_t fmt = *(const uint32_t *)((const uint8_t *)surf + 0xa0u);
        uint32_t boff = *(const uint32_t *)((const uint8_t *)surf + 0xa8u);

        pbam_mfb_last_sid = sid;
        pbam_mfb_last_w = w;
        pbam_mfb_last_h = h;
        pbam_mfb_last_fmt = fmt;

        if (!md || w == 0 || w > 4096u || h == 0 || h > 4096u || bpr < w * 4u) {
            last_err = 7u;
            surf->release();
            continue;
        }
        IOByteCount md_len = md->getLength();
        if ((uint64_t)boff + (uint64_t)bpr * (uint64_t)h > (uint64_t)md_len) {
            boff = 0u;
            if ((uint64_t)bpr * (uint64_t)h > (uint64_t)md_len) {
                last_err = 7u;
                surf->release();
                continue;
            }
        }

        pbam_mfb_blit_err = 0xau;
        pbam_mfb_stamp();
        IOReturn pr = md->prepare(kIODirectionOut);
        if (pr != kIOReturnSuccess) {
            last_err = 9u;
            surf->release();
            continue;
        }
        if (g_pbam_blit_lock) {
            IOLockLock(g_pbam_blit_lock);
        }
        g_pbam_fb_console_en = 0;

        uint32_t copy_w = w < 720u ? w : 720u;
        uint32_t copy_h = h < 1520u ? h : 1520u;
        uint32_t nz = 0;
        uint32_t err = 0;
        bool swap_rb = (fmt == 0x52474241u || fmt == 0x41424752u); /* RGBA / ABGR */
        for (uint32_t y = 0; y < copy_h; y++) {
            IOByteCount got = md->readBytes((IOByteCount)boff + (IOByteCount)y * (IOByteCount)bpr,
                                            g_pbam_row_buf, (IOByteCount)copy_w * 4u);
            if (got == 0) {
                err = 8u;
                break;
            }
            volatile uint32_t *dst = g_pbam_fb_ptr + y * 720u;
            if (idx == 0) {
                for (uint32_t x = 0; x < copy_w; x++) {
                    uint32_t px = g_pbam_row_buf[x];
                    if (swap_rb) {
                        px = ((px & 0xffu) << 16) | (px & 0x0000ff00u) | ((px >> 16) & 0xffu);
                    } else {
                        px &= 0x00ffffffu;
                    }
                    dst[x] = px;
                    if (px != 0) {
                        nz++;
                    }
                }
                for (uint32_t x = copy_w; x < 720u; x++) {
                    dst[x] = 0u;
                }
            } else {
                for (uint32_t x = 0; x < copy_w; x++) {
                    uint32_t px = g_pbam_row_buf[x];
                    uint32_t alpha = (px >> 24) & 0xffu;
                    uint32_t rgb = swap_rb
                        ? (((px & 0xffu) << 16) | (px & 0x0000ff00u) | ((px >> 16) & 0xffu))
                        : (px & 0x00ffffffu);
                    if (alpha != 0u || rgb != 0u) {
                        dst[x] = rgb;
                        nz++;
                    }
                }
            }
        }
        if (idx == 0 && err == 0 && copy_h < 1520u) {
            for (uint32_t y = copy_h; y < 1520u; y++) {
                volatile uint32_t *dst = g_pbam_fb_ptr + y * 720u;
                for (uint32_t x = 0; x < 720u; x++) {
                    dst[x] = 0u;
                }
            }
        }
        __asm__ volatile("dsb sy" ::: "memory");
        if (g_pbam_blit_lock) {
            IOLockUnlock(g_pbam_blit_lock);
        }
        md->complete(kIODirectionOut);
        surf->release();
        total_nz += nz;
        if (err == 0) {
            any_ok = 1;
        } else {
            last_err = err;
        }
    }

    pbam_mfb_last_nz = total_nz;
    if (any_ok) {
        pbam_mfb_blits = pbam_mfb_blits + 1;
        pbam_mfb_blit_err = last_err;
    } else {
        pbam_mfb_blit_err = last_err;
    }
}

class IOMobileFramebufferUserClient final : public IOUserClient {
    OSDeclareDefaultStructors(IOMobileFramebufferUserClient)
public:
    task_t m_task = nullptr;
    mach_port_t m_notif_port[6] = {};
    uint64_t m_notif_refcon[6] = {};
    OSAsyncReference64 m_notif_async[6] = {};
    uint8_t m_notif_en[6] = {};

    static IOReturn sendVblAsync(OSAsyncReference64 ref, IOReturn result,
                                 io_user_reference_t args[], UInt32 numArgs,
                                 IOOptionBits options) {
        return sendAsyncResult64WithOptions(ref, result, args, numArgs, options);
    }

    void cleanupNotifications() {
        mach_port_t to_release[6] = {};
        if (g_mfb_vbl_lock) IOLockLock(g_mfb_vbl_lock);
        for (uint32_t i = 0u; i < kMaxMfbClients; i++) {
            if (g_mfb_clients[i] == this) g_mfb_clients[i] = nullptr;
        }
        for (uint32_t t = 0u; t < 6u; t++) {
            m_notif_en[t] = 0u;
            to_release[t] = m_notif_port[t];
            m_notif_port[t] = MACH_PORT_NULL;
        }
        if (g_mfb_vbl_lock) IOLockUnlock(g_mfb_vbl_lock);
        for (uint32_t t = 0u; t < 6u; t++) {
            if (to_release[t] != MACH_PORT_NULL) {
                releaseNotificationPort(to_release[t]);
            }
        }
    }

    bool initWithTask(task_t owningTask, void *securityID, UInt32 type,
                      OSDictionary *properties) override {
        if (!IOUserClient::initWithTask(owningTask, securityID, type, properties)) {
            return false;
        }
        m_task = owningTask;
        for (uint32_t t = 0u; t < 6u; t++) {
            m_notif_port[t] = MACH_PORT_NULL;
            m_notif_refcon[t] = 0ULL;
            m_notif_en[t] = 0u;
            bzero(m_notif_async[t], sizeof(OSAsyncReference64));
        }
        if (!g_mfb_vbl_lock) {
            g_mfb_vbl_lock = IOLockAlloc();
        }
        if (g_mfb_vbl_lock) {
            IOLockLock(g_mfb_vbl_lock);
            for (uint32_t i = 0u; i < kMaxMfbClients; i++) {
                if (!g_mfb_clients[i]) {
                    g_mfb_clients[i] = this;
                    break;
                }
            }
            IOLockUnlock(g_mfb_vbl_lock);
        }
        return true;
    }

    IOReturn registerNotificationPort(mach_port_t port, UInt32 type,
                                      io_user_reference_t refCon) override {
        // Count even rejected registrations; reg_mask only records accepted ports.
        __sync_fetch_and_add(&pbam_mfb_reg_calls, 1u);
        if (type >= 6u) {
            return kIOReturnBadArgument;
        }
        mach_port_t old_port = MACH_PORT_NULL;
        if (g_mfb_vbl_lock) IOLockLock(g_mfb_vbl_lock);
        old_port = m_notif_port[type];
        m_notif_en[type] = 0u;
        m_notif_port[type] = port;
        m_notif_refcon[type] = (uint64_t)refCon;
        if (port != MACH_PORT_NULL) {
            pbam_mfb_reg_mask = pbam_mfb_reg_mask | (1u << type);
        }
        if (g_mfb_vbl_lock) IOLockUnlock(g_mfb_vbl_lock);
        if (old_port != MACH_PORT_NULL) {
            releaseNotificationPort(old_port);
        }
        return kIOReturnSuccess;
    }

    IOReturn registerNotificationPort(mach_port_t port, UInt32 type,
                                      UInt32 refCon) override {
        return registerNotificationPort(port, type, (io_user_reference_t)refCon);
    }

    void free() override {
        // initWithTask publishes this client before attach/start can fail.
        // Those openClient error paths release without stop/clientClose.
        cleanupNotifications();
        IOUserClient::free();
    }

    void stop(IOService *provider) override {
        cleanupNotifications();
        IOUserClient::stop(provider);
    }

    IOReturn clientClose() override {
        cleanupNotifications();
        terminate();
        return kIOReturnSuccess;
    }

    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
                            IOExternalMethodDispatch *, OSObject *, void *) override {
        pbam_mfb_calls = pbam_mfb_calls + 1;
        if (selector < 64u) {
            pbam_mfb_sel_lo = pbam_mfb_sel_lo | (1ULL << selector);
        } else if (selector < 128u) {
            pbam_mfb_sel_hi = pbam_mfb_sel_hi | (1ULL << (selector - 64u));
        }
        uint8_t sel8 = (uint8_t)(selector & 0xffu);
        pbam_mfb_sel_ring[pbam_mfb_sel_idx & 7u] = sel8;
        pbam_mfb_sel_idx = pbam_mfb_sel_idx + 1;
        if (pbam_mfb_first_cnt < 8u) {
            pbam_mfb_first_sels[pbam_mfb_first_cnt++] = sel8;
        }
        if ((int32_t)sel8 != pbam_mfb_last_sel) {
            pbam_mfb_dedup_ring[pbam_mfb_dedup_idx & 3u] = sel8;
            pbam_mfb_dedup_idx = pbam_mfb_dedup_idx + 1;
            pbam_mfb_last_sel = (int32_t)sel8;
        }
        if (args) {
            if (selector == 6u || selector == 28u || selector == 57u ||
                selector == 74u || selector == 78u || selector == 79u) {
                uint32_t ci = __sync_fetch_and_add(&g_mfb_call_log_cnt, 1u);
                if (ci < 16u) {
                    PbamMfbCallRec &rec = g_mfb_call_log[ci];
                    rec.sel = selector;
                    rec.scInCnt = args->scalarInputCount;
                    rec.stInSz = args->structureInputSize;
                    rec.stOutSz = args->structureOutputSize;
                    rec.sc0 = (args->scalarInput && args->scalarInputCount > 0u) ? args->scalarInput[0] : 0ULL;
                    rec.sc1 = (args->scalarInput && args->scalarInputCount > 1u) ? args->scalarInput[1] : 0ULL;
                    rec.sc2 = (args->scalarInput && args->scalarInputCount > 2u) ? args->scalarInput[2] : 0ULL;
                }
            }
            switch (selector) {
            case 4: /* swap_begin: out_sc=1 */
                __sync_fetch_and_add(&pbam_mfb_begins, 1u);
                if (args->scalarOutput && args->scalarOutputCount >= 1) {
                    args->scalarOutput[0] = (uint64_t)(pbam_mfb_swap_id++);
                    args->scalarOutputCount = 1;
                } else {
                    args->scalarOutputCount = 0;
                }
                args->structureOutputSize = 0;
                break;
            case 8: /* get_display_size: out_sc=2 */
                if (args->scalarOutput && args->scalarOutputCount >= 2) {
                    args->scalarOutput[0] = 720ULL;
                    args->scalarOutput[1] = 1520ULL;
                    args->scalarOutputCount = 2;
                } else {
                    args->scalarOutputCount = 0;
                }
                args->structureOutputSize = 0;
                break;
            case 3: case 7: case 14: case 15: case 18:
            case 25: case 28: case 48: case 49: /* out_sc=1 */
                if (args->scalarOutput && args->scalarOutputCount >= 1) {
                    // Nonzero compatibility PPI for the legacy dot-pitch query.
                    args->scalarOutput[0] = selector == 28 ? 326ULL : 0ULL;
                    args->scalarOutputCount = 1;
                } else {
                    args->scalarOutputCount = 0;
                }
                args->structureOutputSize = 0;
                break;
            case 57: /* stock default 6 (0xfffffff005c83eb0) */
                if (args->scalarOutput && args->scalarOutputCount >= 1) {
                    args->scalarOutput[0] = 6ULL;
                    args->scalarOutputCount = 1;
                } else {
                    args->scalarOutputCount = 0;
                }
                args->structureOutputSize = 0;
                return kIOReturnUnsupported;
            case 78: case 79: /* do not advertise unimplemented legacy operations */
                args->scalarOutputCount = 0;
                args->structureOutputSize = 0;
                return kIOReturnUnsupported;
            case 74: /* scIn=1, scOut=1, stOut=0x40 */
                if (args->scalarOutput && args->scalarOutputCount >= 1) {
                    args->scalarOutput[0] = 0ULL;
                    args->scalarOutputCount = 1;
                } else {
                    args->scalarOutputCount = 0;
                }
                if (args->structureOutput && args->structureOutputSize > 0) {
                    bzero(args->structureOutput, args->structureOutputSize);
                    if (args->structureOutputSize > 0x40u) {
                        args->structureOutputSize = 0x40u;
                    }
                } else {
                    args->structureOutputSize = 0;
                }
                break;
            case 24: /* get_display_area: out_st=0x10 */
                if (args->structureOutput && args->structureOutputSize >= 16) {
                    int32_t r[4] = { 0, 0, 720, 1520 };
                    memcpy(args->structureOutput, r, sizeof(r));
                    args->structureOutputSize = sizeof(r);
                } else {
                    args->structureOutputSize = 0;
                }
                args->scalarOutputCount = 0;
                break;
            case 29: /* get_canvas_size: out_st=0x8 */
                if (args->structureOutput && args->structureOutputSize >= 8) {
                    uint32_t sz[2] = { 720u, 1520u };
                    memcpy(args->structureOutput, sz, sizeof(sz));
                    args->structureOutputSize = sizeof(sz);
                } else {
                    args->structureOutputSize = 0;
                }
                args->scalarOutputCount = 0;
                break;
            case 27: case 42: case 54: /* out_st=0xc0c / 0x14 / 0x48 */
                if (args->structureOutput && args->structureOutputSize > 0) {
                    bzero(args->structureOutput, args->structureOutputSize);
                }
                args->scalarOutputCount = 0;
                break;
            case 5: /* SwapSubmit */
                pbam_mfb_swaps = pbam_mfb_swaps + 1;
                pbam_mfb_blit_swap(args->structureInput, args->structureInputSize);
                if (args->scalarOutput && args->scalarOutputCount > 0) {
                    for (uint32_t i = 0; i < args->scalarOutputCount; i++) {
                        args->scalarOutput[i] = 0ULL;
                    }
                }
                if (args->structureOutput && args->structureOutputSize > 0) {
                    bzero(args->structureOutput, args->structureOutputSize);
                }
                break;
            case 72: /* enable/disable notify: scIn=4 (cb, ctx, type, flags) */
                pbam_mfb_sel72_cnt = pbam_mfb_sel72_cnt + 1u;
                if (args->scalarInput && args->scalarInputCount >= 3u) {
                    uint64_t cb = args->scalarInput[0];
                    uint64_t ctx = args->scalarInput[1];
                    uint32_t ntype = (uint32_t)args->scalarInput[2];
                    if (ntype < 6u) {
                        if (g_mfb_vbl_lock) IOLockLock(g_mfb_vbl_lock);
                        if (cb != 0ULL && m_notif_port[ntype] != MACH_PORT_NULL) {
                            setAsyncReference64(m_notif_async[ntype], m_notif_port[ntype],
                                                (mach_vm_address_t)cb, (io_user_reference_t)ctx,
                                                m_task);
                            m_notif_en[ntype] = 1u;
                            pbam_mfb_en_mask = pbam_mfb_en_mask | (1u << ntype);
                        } else {
                            m_notif_en[ntype] = 0u;
                        }
                        if (g_mfb_vbl_lock) IOLockUnlock(g_mfb_vbl_lock);
                    }
                }
                args->scalarOutputCount = 0;
                args->structureOutputSize = 0;
                break;
            case 73: /* notification mask: scIn=2 (type, mask), not disable */
                args->scalarOutputCount = 0;
                args->structureOutputSize = 0;
                if (!args->scalarInput || args->scalarInputCount != 2u ||
                    args->scalarInput[0] >= 6u) {
                    return kIOReturnBadArgument;
                }
                /* iOS 16.3 FrameInfo uses (3, tagMask). No masked payloads
                 * are implemented yet; accept an empty mask, reject real
                 * subscriptions, and leave selector 72 callbacks intact. */
                return args->scalarInput[1] == 0ULL
                    ? kIOReturnSuccess : kIOReturnUnsupported;
            default:
                if (args->scalarOutput && args->scalarOutputCount > 0) {
                    for (uint32_t i = 0; i < args->scalarOutputCount; i++) {
                        args->scalarOutput[i] = 0ULL;
                    }
                }
                if (args->structureOutput && args->structureOutputSize > 0) {
                    bzero(args->structureOutput, args->structureOutputSize);
                }
                break;
            }
        }
        pbam_mfb_stamp();
        return kIOReturnSuccess;
    }
};
OSDefineMetaClassAndStructors(IOMobileFramebufferUserClient, IOUserClient)

static void pbam_mfb_vbl_thread(void *ctx __unused, wait_result_t wr __unused) {
    uint64_t delta = 0ULL;
    nanoseconds_to_absolutetime(16666666ULL, &delta);
    if (!delta) delta = 320000ULL;
    for (;;) {
        IOSleep(16);
        OSAsyncReference64 refs[kMaxMfbClients];
        uint32_t n = 0u;
        if (g_mfb_vbl_lock) {
            IOLockLock(g_mfb_vbl_lock);
            for (uint32_t i = 0u; i < kMaxMfbClients; i++) {
                IOMobileFramebufferUserClient *uc = g_mfb_clients[i];
                if (uc && uc->m_notif_en[5] && uc->m_notif_port[5] != MACH_PORT_NULL) {
                    memcpy(refs[n], uc->m_notif_async[5], sizeof(OSAsyncReference64));
                    n++;
                }
            }
            IOLockUnlock(g_mfb_vbl_lock);
        }
        if (n > 0u) {
            uint64_t now = mach_absolute_time();
            io_user_reference_t asyncArgs[6] = {
                (io_user_reference_t)(uint32_t)now,
                (io_user_reference_t)(uint32_t)(now >> 32),
                (io_user_reference_t)(uint32_t)now,
                (io_user_reference_t)(uint32_t)(now >> 32),
                (io_user_reference_t)(uint32_t)delta,
                (io_user_reference_t)(uint32_t)(delta >> 32),
            };
            for (uint32_t i = 0u; i < n; i++) {
                IOReturn rc = IOMobileFramebufferUserClient::sendVblAsync(
                    refs[i], kIOReturnSuccess, asyncArgs, 6u, 1u);
                if (rc == kIOReturnSuccess) {
                    pbam_mfb_vbl_sent = pbam_mfb_vbl_sent + 1u;
                } else {
                    pbam_mfb_vbl_err = (uint32_t)rc;
                }
            }
        }
    }
}

class IOMobileFramebuffer : public IOService {
    OSDeclareDefaultStructors(IOMobileFramebuffer)
private:
    IOReturn openClient(task_t owningTask, void *securityID, UInt32 type,
                        OSDictionary *properties, IOUserClient **handler) {
        if (!handler) {
            return kIOReturnBadArgument;
        }
        *handler = nullptr;
        IOMobileFramebufferUserClient *uc = new IOMobileFramebufferUserClient;
        if (!uc) {
            return kIOReturnNoMemory;
        }
        if (!uc->initWithTask(owningTask, securityID, type, properties)) {
            OSSafeReleaseNULL(uc);
            return kIOReturnError;
        }
        if (!uc->attach(this)) {
            OSSafeReleaseNULL(uc);
            return kIOReturnError;
        }
        if (!uc->start(this)) {
            uc->detach(this);
            OSSafeReleaseNULL(uc);
            return kIOReturnError;
        }
        pbam_mfb_opens = pbam_mfb_opens + 1;
        pbam_mfb_stamp();
        *handler = uc;
        return kIOReturnSuccess;
    }

public:
    bool start(IOService *provider) override {
        if (!IOService::start(provider)) {
            return false;
        }
        OSDictionary *m = IOService::serviceMatching("IOSurfaceRoot");
        if (m) {
            OSIterator *it = IOService::getMatchingServices(m);
            if (it) {
                OSObject *obj = it->getNextObject();
                if (obj) {
                    if (!g_pbam_iosurf_root) {
                        obj->retain();
                        g_pbam_iosurf_root = obj;
                    }
                    pbam_mfb_iosurf_ok = 1;
                }
                it->release();
            }
            m->release();
        }
        if (!g_pbam_blit_lock) {
            g_pbam_blit_lock = IOLockAlloc();
        }
        if (!g_mfb_vbl_lock) {
            g_mfb_vbl_lock = IOLockAlloc();
        }
        if (!g_mfb_vbl_started) {
            g_mfb_vbl_started = 1;
            thread_t th = THREAD_NULL;
            if (kernel_thread_start(pbam_mfb_vbl_thread, nullptr, &th) == KERN_SUCCESS) {
                thread_deallocate(th);
            }
        }
        setProperty("IOUserClientClass", "IOMobileFramebufferUserClient");
        setProperty("IOMFBUUID", pbam_panel_uuid);
        setProperty("canvas-width", 720ULL, 32);
        setProperty("canvas-height", 1520ULL, 32);
        setProperty("display-scale", 2ULL, 32);
        setProperty("display-pipe", 0ULL, 32);
        setProperty("IOMFBDisplayPipe", 0ULL, 32);
        setProperty("dot-pitch", 326ULL, 32);
        setProperty("IOMobileFramebufferID", 0ULL, 32);
        setProperty("IOMFBSupportsRotation", kOSBooleanFalse);
        setProperty("IOMFBDisableFlip", kOSBooleanTrue);
        setProperty("main", kOSBooleanTrue);
        if (OSDictionary *refreshDict = OSDictionary::withCapacity(6)) {
            uint64_t interval_ns = 16666667ULL;
            uint64_t interval_mach = 0ULL;
            nanoseconds_to_absolutetime(interval_ns, &interval_mach);
            if (!interval_mach) interval_mach = 320000ULL;
            auto putU64 = [&](const char *k, uint64_t v) {
                if (OSNumber *num = OSNumber::withNumber(v, 64)) {
                    refreshDict->setObject(k, num);
                    num->release();
                }
            };
            putU64("displayMinRefreshInterval", interval_ns);
            putU64("displayMinRefreshIntervalMachTime", interval_mach);
            putU64("displayMaxRefreshInterval", interval_ns);
            putU64("displayMaxRefreshIntervalMachTime", interval_mach);
            putU64("displayRefreshStep", 0ULL);
            putU64("displayRefreshStepMachTime", 0ULL);
            setProperty("IOMFBDisplayRefresh", refreshDict);
            refreshDict->release();
        }
        setName("AppleCLCD");
        registerService(kIOServiceSynchronous);
        pbam_mfb_stamp();
        return true;
    }

    IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type,
                           OSDictionary *properties, IOUserClient **handler) override {
        return openClient(owningTask, securityID, type, properties, handler);
    }

    IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type,
                           IOUserClient **handler) override {
        return openClient(owningTask, securityID, type, nullptr, handler);
    }
};
OSDefineMetaClassAndStructors(IOMobileFramebuffer, IOService)

class AppleCLCD final : public IOMobileFramebuffer {
    OSDeclareDefaultStructors(AppleCLCD)
};
OSDefineMetaClassAndStructors(AppleCLCD, IOMobileFramebuffer)

static AppleCLCD *g_pbam_mfb_svc = nullptr;

extern "C" void pbam_mfb_late_check(void) {
    static int checked = 0;
    if (checked) {
        return;
    }
    checked = 1;
    OSDictionary *mfm = IOService::serviceMatching("IOMobileFramebuffer");
    if (mfm) {
        OSIterator *mfit = IOService::getMatchingServices(mfm);
        if (mfit) {
            if (mfit->getNextObject()) {
                pbam_mfb_dt_ok |= 2u;
            }
            mfit->release();
        }
        mfm->release();
    }
    if (g_pbam_mfb_svc && (g_pbam_mfb_svc->getState() & kIOServiceMatchedState)) {
        pbam_mfb_dt_ok |= 4u;
    }
    OSDictionary *ksm = IOService::serviceMatching("AppleKeyStore");
    if (ksm) {
        OSIterator *ksit = IOService::getMatchingServices(ksm);
        if (ksit) {
            if (ksit->getNextObject()) {
                pbam_mfb_dt_ok |= 8u;
            }
            ksit->release();
        }
        ksm->release();
    }
    pbam_mfb_stamp();
}

class IONetworkController : public IOService {
    OSDeclareDefaultStructors(IONetworkController)
public:
    bool start(IOService *provider) override {
        if (!IOService::start(provider)) {
            return false;
        }
        static const uint8_t mac[6] = { 0x02, 0x50, 0x42, 0x41, 0x4d, 0x01 };
        OSData *md = OSData::withBytes(mac, sizeof(mac));
        if (md) {
            setProperty("IOMACAddress", md);
            md->release();
        }
        setProperty("IOBuiltin", kOSBooleanTrue);
        setProperty("IOPrimaryInterface", kOSBooleanTrue);
        setProperty("BSD Name", "en0");
        registerService(kIOServiceSynchronous);
        return true;
    }
};
OSDefineMetaClassAndStructors(IONetworkController, IOService)

extern "C" void pbam_start_display(void) {
    if (pbam_mfb_started) {
        return;
    }
    IOService *parent = IOService::getResourceService();
    if (!parent) {
        parent = IOService::getPlatform();
    }
    if (!parent) {
        return;
    }
    IOService *nub = new IOService;
    if (!nub || !nub->init()) {
        OSSafeReleaseNULL(nub);
        return;
    }
    IODeviceMemory *mem = IODeviceMemory::withRange(0x90001000ULL, 720ULL * 1520ULL * 4ULL);
    OSArray *ranges = OSArray::withCapacity(1);
    if (mem && ranges) {
        ranges->setObject(mem);
        nub->setDeviceMemory(ranges);
    }
    OSSafeReleaseNULL(ranges);
    OSSafeReleaseNULL(mem);

    uint32_t pitch = 326u;
    OSData *pitchData = OSData::withBytes(&pitch, sizeof(pitch));
    if (pitchData) {
        nub->setProperty("dot-pitch", pitchData);
        pitchData->release();
    }
    nub->setName("disp0");
    if (!nub->attach(parent) || !nub->start(parent)) {
        nub->detach(parent);
        OSSafeReleaseNULL(nub);
        return;
    }
    nub->registerService(kIOServiceSynchronous);

    IORegistryEntry *armio = IORegistryEntry::fromPath("/arm-io", gIODTPlane);
    if (armio) {
        static const char dt_type[] = "display-subsystem";
        OSData *dt_data = OSData::withBytes(dt_type, sizeof(dt_type));
        if (dt_data) {
            nub->setProperty("device_type", dt_data);
            dt_data->release();
        }
        nub->setName("disp0", gIODTPlane);
        static const char dt_compat[] = "display,pbam00";
        OSData *compat = OSData::withBytes(dt_compat, sizeof(dt_compat));
        if (compat) {
            nub->setProperty("compatible", compat);
            compat->release();
        }
        if (nub->attachToParent(armio, gIODTPlane)) {
            pbam_mfb_dt_ok |= 1u;
        }
        armio->release();
    }

    AppleCLCD *svc = new AppleCLCD;
    if (!svc) {
        return;
    }
    if (!svc->init() || !svc->attach(nub)) {
        OSSafeReleaseNULL(svc);
        return;
    }
    if (!svc->start(nub)) {
        svc->detach(nub);
        OSSafeReleaseNULL(svc);
        return;
    }
    OSDictionary *mfm = IOService::serviceMatching("IOMobileFramebuffer");
    if (mfm) {
        OSIterator *mfit = IOService::getMatchingServices(mfm);
        if (mfit) {
            if (mfit->getNextObject()) {
                pbam_mfb_dt_ok |= 2u;
            }
            mfit->release();
        }
        mfm->release();
    }
    if (svc->getState() & kIOServiceMatchedState) {
        pbam_mfb_dt_ok |= 4u;
    }
    OSDictionary *ksm = IOService::serviceMatching("AppleKeyStore");
    if (ksm) {
        OSIterator *ksit = IOService::getMatchingServices(ksm);
        if (ksit) {
            if (ksit->getNextObject()) {
                pbam_mfb_dt_ok |= 8u;
            }
            ksit->release();
        }
        ksm->release();
    }
    if (IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane)) {
        static const uint8_t wmac[6] = { 0x02, 0x50, 0x42, 0x41, 0x4d, 0x01 };
        static const uint8_t bmac[6] = { 0x02, 0x50, 0x42, 0x41, 0x4d, 0x02 };
        static const uint8_t emac[6] = { 0x02, 0x50, 0x42, 0x41, 0x4d, 0x03 };
        if (!chosen->getProperty("mac-address-wifi0")) {
            if (OSData *d = OSData::withBytes(wmac, sizeof(wmac))) {
                chosen->setProperty("mac-address-wifi0", d);
                d->release();
            }
        }
        if (!chosen->getProperty("mac-address-bluetooth0")) {
            if (OSData *d = OSData::withBytes(bmac, sizeof(bmac))) {
                chosen->setProperty("mac-address-bluetooth0", d);
                d->release();
            }
        }
        if (!chosen->getProperty("mac-address-ethernet0")) {
            if (OSData *d = OSData::withBytes(emac, sizeof(emac))) {
                chosen->setProperty("mac-address-ethernet0", d);
                d->release();
            }
        }
        static const uint8_t ucid[8] = { 0x01, 0x00, 0x41, 0x42, 0x50, 0x00, 0x01, 0x00 };
        if (!chosen->getProperty("unique-chip-id")) {
            if (OSData *d = OSData::withBytes(ucid, sizeof(ucid))) {
                chosen->setProperty("unique-chip-id", d);
                d->release();
            }
        }
        if (!chosen->getProperty("die-id")) {
            if (OSData *d = OSData::withBytes(ucid, sizeof(ucid))) {
                chosen->setProperty("die-id", d);
                d->release();
            }
        }
        static const struct { const char *k; uint32_t v; } kChosenU32[] = {
            { "chip-id", 0x8015u },
            { "board-id", 0x06u },
            { "security-domain", 1u },
            { "production-status", 0u },
            { "certificate-production-status", 0u },
            { "certificate-security-mode", 1u },
            { "effective-production-status-ap", 0u },
            { "effective-security-mode-ap", 1u },
            { "effective-security-mode-sep", 1u },
            { "display-scale", 2u },
        };
        for (size_t i = 0; i < sizeof(kChosenU32) / sizeof(kChosenU32[0]); i++) {
            if (!chosen->getProperty(kChosenU32[i].k)) {
                uint32_t v = kChosenU32[i].v;
                if (OSData *d = OSData::withBytes(&v, sizeof(v))) {
                    chosen->setProperty(kChosenU32[i].k, d);
                    d->release();
                }
            }
        }
        chosen->release();
    }
    if (IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane)) {
        static const char sn[] = "PBAM00IOS163";
        if (!root->getProperty("serial-number")) {
            if (OSData *d = OSData::withBytes(sn, sizeof(sn))) {
                root->setProperty("serial-number", d);
                d->release();
            }
        }
        if (!root->getProperty("IOPlatformSerialNumber")) {
            if (OSString *s = OSString::withCString(sn)) {
                root->setProperty("IOPlatformSerialNumber", s);
                s->release();
            }
        }
        root->release();
    }
    IONetworkController *net = new IONetworkController;
    if (net) {
        if (net->init() && net->attach(parent)) {
            if (!net->start(parent)) {
                net->detach(parent);
            }
        }
        net->release();
    }
    g_pbam_mfb_svc = svc;
    pbam_mfb_started = 1;
    pbam_mfb_stamp();
}
