// PBAM00 native AMFI IOService + UserClient (keeps amfi == NULL for v273/v274 XML entitlements).
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <libkern/libkern.h>

extern "C" {
volatile uint32_t pbam_amfi_opens = 0;
volatile uint32_t pbam_amfi_uc_calls = 0;
volatile uint32_t pbam_amfi_last_sel = 0;
volatile int pbam_amfi_started = 0;
}

class AppleMobileFileIntegrityUserClient final : public IOUserClient {
    OSDeclareDefaultStructors(AppleMobileFileIntegrityUserClient)
public:
    IOReturn clientClose() override {
        terminate();
        return kIOReturnSuccess;
    }

    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
                            IOExternalMethodDispatch *, OSObject *, void *) override {
        pbam_amfi_uc_calls = pbam_amfi_uc_calls + 1;
        pbam_amfi_last_sel = selector;
        if (args) {
            args->scalarOutputCount = 0;
            args->structureOutputSize = 0;
        }
        return kIOReturnSuccess;
    }
};
OSDefineMetaClassAndStructors(AppleMobileFileIntegrityUserClient, IOUserClient)

class AppleMobileFileIntegrity final : public IOService {
    OSDeclareDefaultStructors(AppleMobileFileIntegrity)
private:
    IOReturn openClient(task_t owningTask, void *securityID, UInt32 type,
                        OSDictionary *properties, IOUserClient **handler) {
        if (!handler) {
            return kIOReturnBadArgument;
        }
        *handler = nullptr;
        AppleMobileFileIntegrityUserClient *uc = new AppleMobileFileIntegrityUserClient;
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
        pbam_amfi_opens = pbam_amfi_opens + 1;
        *handler = uc;
        return kIOReturnSuccess;
    }

public:
    bool start(IOService *provider) override {
        if (!IOService::start(provider)) {
            return false;
        }
        setProperty("IOUserClientClass", "AppleMobileFileIntegrityUserClient");
        registerService();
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
OSDefineMetaClassAndStructors(AppleMobileFileIntegrity, IOService)

extern "C" void pbam_start_amfi(void) {
    if (pbam_amfi_started) {
        return;
    }
    IOService *provider = IOService::getResourceService();
    if (!provider) {
        return;
    }
    AppleMobileFileIntegrity *svc = new AppleMobileFileIntegrity;
    if (!svc) {
        return;
    }
    if (!svc->init() || !svc->attach(provider)) {
        OSSafeReleaseNULL(svc);
        return;
    }
    if (!svc->start(provider)) {
        svc->detach(provider);
        OSSafeReleaseNULL(svc);
        return;
    }
    pbam_amfi_started = 1;
}
