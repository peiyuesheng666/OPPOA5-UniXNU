// PBAM00 board glue for upstream UniXNU/AppleKeyStoreState (AppleKeyStore + AppleKeyStoreUserClient).
#include <IOKit/IOService.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSSymbol.h>
#include <libkern/libkern.h>

extern "C" IOService *native_keyevents_allocate(void);

extern "C" {
volatile uint32_t pbam_aks_opens = 0;
volatile uint32_t pbam_aks_calls = 0;
volatile uint32_t pbam_aks_refused = 0;
volatile int pbam_aks_started = 0;

void native_keyevents_open_refused(void) {
    pbam_aks_refused = pbam_aks_refused + 1;
}

bool native_aks_state_enabled(void) {
    return true;
}

uint32_t native_aks_lock_state(void) {
    return 0; /* unlocked, no passcode */
}

int native_aks_per_user_not_found(void) {
    return 0;
}

int native_aks_soft_screen_lock(void) {
    return 0;
}

size_t native_aks_device_id(uint8_t *out, size_t capacity) {
    if (!out || !capacity) return 0;
    size_t n = 0;
    IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane);
    if (chosen) {
        OSData *data = OSDynamicCast(OSData, chosen->getProperty("unique-chip-id"));
        if (data && data->getLength() > 0) {
            n = data->getLength() < capacity ? data->getLength() : capacity;
            memcpy(out, data->getBytesNoCopy(), n);
        }
        OSSafeReleaseNULL(chosen);
    }
    if (n == 0) {
        static const uint8_t fallback_id[8] = { 0x78, 0x56, 0x34, 0x12, 0x00, 0x00, 0x00, 0x00 };
        n = sizeof(fallback_id) < capacity ? sizeof(fallback_id) : capacity;
        memcpy(out, fallback_id, n);
    }
    return n;
}

void native_aks_opened(void) {
    pbam_aks_opens = pbam_aks_opens + 1;
}

void native_aks_call(uint32_t selector, int32_t result) {
    (void)selector;
    (void)result;
    pbam_aks_calls = pbam_aks_calls + 1;
}

void native_aks_call_detail(uint32_t selector, uint32_t scalar_in_count, uint64_t scalar_in0, int32_t result) {
    (void)selector;
    (void)scalar_in_count;
    (void)scalar_in0;
    (void)result;
}

void pbam_start_keystore(void) {
    if (pbam_aks_started) return;
    IOService *provider = IOService::getResourceService();
    if (!provider) return;
    IOService *service = native_keyevents_allocate();
    if (!service) return;
    if (!service->init() || !service->attach(provider)) {
        OSSafeReleaseNULL(service);
        return;
    }
    if (!service->start(provider)) {
        service->detach(provider);
        OSSafeReleaseNULL(service);
        return;
    }
    pbam_aks_started = 1;
}
}
