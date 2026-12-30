// Generated from 20D47 stock.arm64 IOHIDFamily (vtable 0xfffffff006cc7ac8, 207 slots).
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>

class IOHIDDevice : public IOService {
  OSDeclareAbstractStructors(IOHIDDevice)
protected:
  unsigned char originalPrivate[0xd0 - sizeof(IOService)];
public:
  using IOService::setProperty;
  kern_return_t Dispatch(const IORPC rpc) override;
  void free(void) override;
  bool init(OSDictionary *dictionary = nullptr) override;
  bool setProperty(const OSSymbol *aKey, OSObject *anObject) override;
  bool willTerminate(IOService *provider, IOOptionBits options) override;
  bool start(IOService *provider) override;
  void stop(IOService *provider) override;
  bool handleOpen(IOService *forClient, IOOptionBits options, void *arg) override;
  void handleClose(IOService *forClient, IOOptionBits options) override;
  bool handleIsOpen(const IOService *forClient) const override;
  bool matchPropertyTable(OSDictionary *table, SInt32 *score) override;
  IOReturn message(UInt32 type, IOService *provider, void *argument = nullptr) override;
  IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type,
                         OSDictionary *properties, IOUserClient **handler) override;
  virtual bool handleStart(IOService *provider);
  virtual void opaque169(void);
  virtual void opaque170(void);
  virtual OSString *newTransportString(void) const;
  virtual void opaque172(void);
  virtual OSString *newProductString(void) const;
  virtual void opaque174(void);
  virtual void opaque175(void);
  virtual void opaque176(void);
  virtual void opaque177(void);
  virtual void opaque178(void);
  virtual void opaque179(void);
  virtual IOReturn newReportDescriptor(IOMemoryDescriptor **descriptor) const = 0;
  virtual IOReturn handleReport(IOMemoryDescriptor *report, unsigned reportType = 0, IOOptionBits options = 0);
  virtual void opaque182(void);
  virtual void opaque183(void);
  virtual void opaque184(void);
  virtual void opaque185(void);
  virtual void opaque186(void);
  virtual void opaque187(void);
  virtual void opaque188(void);
  virtual void opaque189(void);
  virtual void opaque190(void);
  virtual void opaque191(void);
  virtual void opaque192(void);
  virtual void opaque193(void);
  virtual void opaque194(void);
  virtual void opaque195(void);
  virtual void opaque196(void);
  virtual void opaque197(void);
  virtual void opaque198(void);
  virtual void opaque199(void);
  virtual void opaque200(void);
  virtual void opaque201(void);
  virtual void opaque202(void);
  virtual void opaque203(void);
  virtual void opaque204(void);
  virtual void opaque205(void);
  virtual void opaque206(void);
};
static_assert(sizeof(IOService) == 0x88, "IOService ABI changed");
static_assert(sizeof(IOHIDDevice) == 0xd0, "IOHIDDevice ABI changed");
