// Mock IOKit only: the client and openClient below are copied from production.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <algorithm>
using UInt32 = uint32_t;
using IOReturn = uint32_t;
using task_t = void *;
using mach_port_t = uint64_t;
using io_user_reference_t = uint64_t;
using IOOptionBits = uint32_t;
using OSAsyncReference64 = uint64_t[8];
constexpr mach_port_t MACH_PORT_NULL = 0;
constexpr IOReturn kIOReturnSuccess = 0;
constexpr IOReturn kIOReturnBadArgument = 1;
constexpr IOReturn kIOReturnNoMemory = 2;
constexpr IOReturn kIOReturnError = 3;
struct OSDictionary {};
struct IOLock {};
static IOLock lock;
static unsigned lock_depth;
IOLock *IOLockAlloc() { return &lock; }
void IOLockLock(IOLock *p) { assert(p == &lock && lock_depth++ == 0); }
void IOLockUnlock(IOLock *p) { assert(p == &lock && --lock_depth == 0); }
static bool init_ok = true, attach_ok = true, start_ok = true;
static unsigned freed, detached, stopped, terminated, allocated;
static unsigned releases[128];
class IOService { public: virtual ~IOService() = default; };
class IOUserClient : public IOService {
public:
    IOUserClient() { ++allocated; }
    virtual bool initWithTask(task_t, void *, UInt32, OSDictionary *) { return init_ok; }
    virtual IOReturn registerNotificationPort(mach_port_t, UInt32, io_user_reference_t) { return 0; }
    virtual IOReturn registerNotificationPort(mach_port_t, UInt32, UInt32) { return 0; }
    virtual void stop(IOService *) { ++stopped; }
    virtual IOReturn clientClose() { return 0; }
    virtual void free() { ++freed; }
    void release() { free(); delete this; }
    bool attach(IOService *) { return attach_ok; }
    bool start(IOService *) { return start_ok; }
    void detach(IOService *) { ++detached; }
    void terminate() { ++terminated; }
    static IOReturn releaseNotificationPort(mach_port_t port) {
        assert(lock_depth == 0 && port > 0 && port < 128);
        ++releases[port];
        return 0;
    }
    static IOReturn sendAsyncResult64WithOptions(OSAsyncReference64, IOReturn,
                                                io_user_reference_t[], UInt32, IOOptionBits) { return 0; }
};
#define OSDeclareDefaultStructors(T)
#define OSSafeReleaseNULL(p) do { if (p) { (p)->release(); (p) = nullptr; } } while (0)
class IOMobileFramebufferUserClient;
static constexpr uint32_t kMaxMfbClients = 32;
static IOLock *g_mfb_vbl_lock = nullptr;
static IOMobileFramebufferUserClient *g_mfb_clients[kMaxMfbClients];
static uint32_t pbam_mfb_reg_calls, pbam_mfb_reg_mask, pbam_mfb_opens;
void pbam_mfb_stamp() {}
PRODUCTION_CLIENT
class Framebuffer : public IOService {
public:
PRODUCTION_OPEN_CLIENT
};
static void slots_empty() {
    for (auto *p : g_mfb_clients) assert(p == nullptr);
    assert(lock_depth == 0);
}
static void failed_open(bool init, bool attach, bool start, unsigned expected_detach) {
    init_ok = init; attach_ok = attach; start_ok = start;
    const unsigned before = freed, detach_before = detached;
    Framebuffer fb;
    IOUserClient *result = reinterpret_cast<IOUserClient *>(uintptr_t(1));
    assert(fb.openClient(nullptr, nullptr, 0, nullptr, &result) == kIOReturnError);
    assert(result == nullptr && freed == before + 1);
    assert(detached == detach_before + expected_detach);
    slots_empty();
}
int main() {
    Framebuffer fb;
    assert(fb.openClient(nullptr, nullptr, 0, nullptr, nullptr) == kIOReturnBadArgument);
    assert(allocated == 0);
    failed_open(false, true, true, 0); // Base initialization fails before insertion.
    failed_open(true, false, true, 0); // Inserted client released after attach failure.
    failed_open(true, true, false, 1); // Inserted client released after start failure.
    init_ok = attach_ok = start_ok = true;
    IOUserClient *base = nullptr;
    assert(fb.openClient(nullptr, nullptr, 0, nullptr, &base) == kIOReturnSuccess);
    auto *client = static_cast<IOMobileFramebufferUserClient *>(base);
    assert(g_mfb_clients[0] == client);
    for (uint32_t t = 0; t < 6; ++t) {
        assert(client->registerNotificationPort(t + 1, t, uint64_t(0)) == 0);
        client->m_notif_en[t] = 1;
    }
    // Final release with neither stop nor clientClose must detach and drop all ports.
    client->release();
    slots_empty();
    for (unsigned p = 1; p <= 6; ++p) assert(releases[p] == 1);
    assert(fb.openClient(nullptr, nullptr, 0, nullptr, &base) == kIOReturnSuccess);
    client = static_cast<IOMobileFramebufferUserClient *>(base);
    assert(client->registerNotificationPort(7, 5, uint64_t(0)) == 0);
    assert(client->registerNotificationPort(8, 5, uint64_t(0)) == 0);
    assert(releases[7] == 1 && releases[8] == 0);
    assert(client->clientClose() == 0);
    assert(terminated == 1);
    slots_empty();
    assert(releases[8] == 1);
    client->stop(&fb);
    client->release();
    assert(stopped == 1 && releases[8] == 1); // All three cleanup paths are idempotent.
    for (unsigned i = 0; i < 64; ++i) failed_open(true, false, true, 0);
    assert(allocated == freed && pbam_mfb_opens == 2);
    puts("PASS: init/attach/start failures, final release, six ports, close/stop/free idempotence, 64 slot reuses");
}
