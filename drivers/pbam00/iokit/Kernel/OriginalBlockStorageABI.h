// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>

typedef UInt32 IOStorageUnmapOptions;
typedef UInt8  IOStoragePriority;
typedef UInt32 IOStorageSynchronizeOptions;
typedef UInt64 IOStorageGetProvisionStatusOptions;
typedef UInt16 IOStorageOptions;

struct IOStorageAttributes {
  IOStorageOptions options;
  UInt8 reserved0016[6];
  UInt64 reserved0064[3];
};
typedef void (*IOStorageCompletionAction)(void *target, void *parameter, IOReturn status, UInt64 actualByteCount);
struct IOStorageCompletion {
  void *target;
  IOStorageCompletionAction action;
  void *parameter;
};
struct IOBlockStorageDeviceExtent {
  UInt64 blockStart;
  UInt64 blockCount;
};
struct IOBlockStorageProvisionDeviceExtent {
  UInt64 blockStart;
  UInt64 blockCount;
  UInt8 provisionType;
  UInt8 reserved[7];
};

class IOBlockStorageDevice : public IOService {
  OSDeclareAbstractStructors(IOBlockStorageDevice)
protected:
  struct ExpansionData {};
  ExpansionData *_expansionData;
public:
  using IORegistryEntry::getProperty;
  virtual bool init(OSDictionary *properties) override;
  virtual OSObject *getProperty(const OSSymbol *key) const override;
  virtual IOReturn setProperties(OSObject *properties) override;
  virtual IOReturn doEjectMedia(void) = 0;
  virtual IOReturn doFormatMedia(UInt64 byteCapacity) = 0;
  virtual UInt32 doGetFormatCapacities(UInt64 *capacities, UInt32 capacitiesMaxCount) const = 0;
  virtual IOReturn doSynchronizeCache(void);
  virtual char *getVendorString(void) = 0;
  virtual char *getProductString(void) = 0;
  virtual char *getRevisionString(void) = 0;
  virtual char *getAdditionalDeviceInfoString(void) = 0;
  virtual IOReturn reportBlockSize(UInt64 *blockSize) = 0;
  virtual IOReturn reportEjectability(bool *isEjectable) = 0;
  virtual IOReturn reportMaxValidBlock(UInt64 *maxBlock) = 0;
  virtual IOReturn reportMediaState(bool *mediaPresent, bool *changedState = 0) = 0;
  virtual IOReturn reportRemovability(bool *isRemovable) = 0;
  virtual IOReturn reportWriteProtection(bool *isWriteProtected) = 0;
  virtual IOReturn getWriteCacheState(bool *enabled);
  virtual IOReturn setWriteCacheState(bool enabled);
  virtual IOReturn doAsyncReadWrite(IOMemoryDescriptor *buffer, UInt64 block, UInt64 nblks,
                                    IOStorageAttributes *attributes, IOStorageCompletion *completion) = 0;
  virtual IOReturn requestIdle(void);
  virtual IOReturn doUnmap(IOBlockStorageDeviceExtent *extents, UInt32 extentsCount,
                           IOStorageUnmapOptions options = 0);
  virtual IOReturn doSetPriority(IOBlockStorageDeviceExtent *extents, UInt32 extentsCount,
                                 IOStoragePriority priority);
  virtual IOReturn doSynchronize(UInt64 block, UInt64 nblks,
                                 IOStorageSynchronizeOptions options = 0);
  virtual IOReturn doGetProvisionStatus(UInt64 block, UInt64 nblks, UInt32 *extentsCount,
                                        IOBlockStorageProvisionDeviceExtent *extents,
                                        IOStorageGetProvisionStatusOptions options = 0);
};
static_assert(sizeof(IOService) == 0x88, "IOService ABI changed");
static_assert(sizeof(IOBlockStorageDevice) == 0x90, "IOBlockStorageDevice ABI changed");
