// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "OriginalBlockStorageABI.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSSymbol.h>
#include <libkern/c++/OSIterator.h>

extern "C" {
int pbam_emmc_ensure_ready(void);
int pbam_emmc_read_blocks(uint32_t lba, uint32_t nsec, void *dst);
void *pbam_emmc_dma_buf(void);
extern volatile uint64_t pbam_dslot_buf[32];
}

static IOLock *gPbamEmmcLock = nullptr;
static uint8_t *gPbamEmmcBounce = nullptr;
static volatile uint32_t gPbamBlkWins = 0;
static volatile uint32_t gPbamBlkReads = 0;
static volatile uint32_t gPbamBlkErrs = 0;

static constexpr uint32_t kPbamUserdataStartLba = 25903104U;
static constexpr uint32_t kPbamBounceSectors = 128U;
static constexpr size_t kPbamBounceBytes = kPbamBounceSectors * 512U;
static uint8_t gPbamBlkBounce[kPbamBounceBytes] __attribute__((aligned(16384)));

static void pbam_blk_hex(char *dst, uint32_t val, int digits)
{
  static const char hx[] = "0123456789abcdef";
  for (int i = digits - 1; i >= 0; --i) {
    dst[i] = hx[val & 0xfU];
    val >>= 4;
  }
}

static void pbam_blk_mark()
{
  volatile uint64_t *sl = pbam_dslot_buf;
  uint64_t bs = sl[3] ? sl[3] : sl[0];
  if (!bs) return;
  char msg[13];
  msg[0] = 'B';
  pbam_blk_hex(msg + 1, gPbamBlkWins, 1);
  msg[2] = ' ';
  msg[3] = 'R';
  pbam_blk_hex(msg + 4, gPbamBlkReads, 4);
  msg[8] = ' ';
  msg[9] = 'E';
  pbam_blk_hex(msg + 10, gPbamBlkErrs, 2);
  msg[12] = '\0';
  volatile char *o = (volatile char *)(uintptr_t)(bs + 480 + 63);
  for (int i = 0; i < 12; ++i) o[i] = msg[i];
  __asm__ volatile("dsb sy":::"memory");
}

class PbamEmmcBlockDevice : public IOBlockStorageDevice {
  OSDeclareDefaultStructors(PbamEmmcBlockDevice)
  uint64_t startLba = 0;
  uint64_t blockCount = 0;
  char winName[32] = {};
  bool online = false;
public:
  bool initWindow(const char *name, uint64_t lba, uint64_t blocks);
  bool start(IOService *provider) override;
  IOReturn doEjectMedia(void) override { return kIOReturnUnsupported; }
  IOReturn doFormatMedia(UInt64) override { return kIOReturnUnsupported; }
  UInt32 doGetFormatCapacities(UInt64 *, UInt32) const override { return 0; }
  IOReturn doSynchronizeCache(void) override { return kIOReturnSuccess; }
  char *getVendorString(void) override { return const_cast<char *>("PBAM00"); }
  char *getProductString(void) override { return winName; }
  char *getRevisionString(void) override { return const_cast<char *>("1.0"); }
  char *getAdditionalDeviceInfoString(void) override { return const_cast<char *>("SHNGROOT eMMC window"); }
  IOReturn reportBlockSize(UInt64 *blockSize) override { *blockSize = 512; return kIOReturnSuccess; }
  IOReturn reportEjectability(bool *isEjectable) override { *isEjectable = false; return kIOReturnSuccess; }
  IOReturn reportMaxValidBlock(UInt64 *maxBlock) override { *maxBlock = blockCount - 1; return kIOReturnSuccess; }
  IOReturn reportMediaState(bool *mediaPresent, bool *changedState) override {
    if (mediaPresent) *mediaPresent = online;
    if (changedState) *changedState = false;
    return kIOReturnSuccess;
  }
  IOReturn reportRemovability(bool *isRemovable) override { *isRemovable = false; return kIOReturnSuccess; }
  IOReturn reportWriteProtection(bool *isWriteProtected) override { *isWriteProtected = true; return kIOReturnSuccess; }
  IOReturn getWriteCacheState(bool *enabled) override { *enabled = false; return kIOReturnSuccess; }
  IOReturn setWriteCacheState(bool) override { return kIOReturnUnsupported; }
  IOReturn doSynchronize(UInt64, UInt64, IOStorageSynchronizeOptions) override { return kIOReturnSuccess; }
  IOReturn doAsyncReadWrite(IOMemoryDescriptor *buffer, UInt64 block, UInt64 nblks,
                            IOStorageAttributes *attributes, IOStorageCompletion *completion) override;
};

static const OSMetaClass * const kPbamIOBlockStorageDeviceMetaClass =
    reinterpret_cast<const OSMetaClass *>(0xfffffff00ba551d0ULL);
PbamEmmcBlockDevice::MetaClass::MetaClass()
    : OSMetaClass("PbamEmmcBlockDevice", kPbamIOBlockStorageDeviceMetaClass, sizeof(PbamEmmcBlockDevice)) {}
PbamEmmcBlockDevice::MetaClass PbamEmmcBlockDevice::gMetaClass;
const OSMetaClass * const PbamEmmcBlockDevice::metaClass = &PbamEmmcBlockDevice::gMetaClass;
const OSMetaClass * const PbamEmmcBlockDevice::superClass = kPbamIOBlockStorageDeviceMetaClass;
PbamEmmcBlockDevice::PbamEmmcBlockDevice(const OSMetaClass *meta) : IOBlockStorageDevice(meta) {}
PbamEmmcBlockDevice::~PbamEmmcBlockDevice() {}
const OSMetaClass *PbamEmmcBlockDevice::getMetaClass() const { return &gMetaClass; }
OSDefineDefaultStructors(PbamEmmcBlockDevice, IOBlockStorageDevice)

bool PbamEmmcBlockDevice::initWindow(const char *name, uint64_t lba, uint64_t blocks)
{
  if (!IOService::init(nullptr)) return false;
  setProperty("device-type", "Generic");
  startLba = lba;
  blockCount = blocks;
  memset(winName, 0, sizeof(winName));
  strlcpy(winName, name, sizeof(winName));
  online = (blocks > 0);
  return online;
}

bool PbamEmmcBlockDevice::start(IOService *provider)
{
  if (!IOService::start(provider)) return false;
  if (OSDictionary *devChars = OSDictionary::withCapacity(2)) {
    if (OSString *med = OSString::withCString("Solid State")) {
      devChars->setObject("Medium Type", med);
      med->release();
    }
    setProperty("Device Characteristics", devChars);
    devChars->release();
  }
  if (OSDictionary *proto = OSDictionary::withCapacity(2)) {
    if (OSString *ic = OSString::withCString("Internal")) {
      proto->setObject("Physical Interconnect", ic);
      proto->setObject("Physical Interconnect Location", ic);
      ic->release();
    }
    setProperty("Protocol Characteristics", proto);
    proto->release();
  }
  static const struct { const char *key; uint64_t value; } kLimits[] = {
    {"Maximum Block Count Read", 256},
    {"Maximum Byte Count Read", 131072},
    {"Maximum Segment Count Read", 32},
  };
  for (const auto &lim : kLimits) {
    if (OSNumber *num = OSNumber::withNumber(lim.value, 64)) {
      setProperty(lim.key, num);
      num->release();
    }
  }
  setProperty("PbamWindowName", winName);
  registerService();
  return true;
}

IOReturn PbamEmmcBlockDevice::doAsyncReadWrite(IOMemoryDescriptor *buffer, UInt64 block, UInt64 nblks,
                                               IOStorageAttributes *, IOStorageCompletion *completion)
{
  if (!buffer || !completion || !completion->action || !nblks ||
      block >= blockCount || nblks > blockCount - block ||
      buffer->getLength() < nblks * 512ULL) {
    return kIOReturnBadArgument;
  }
  if (buffer->getDirection() == kIODirectionOut) {
    completion->action(completion->target, completion->parameter, kIOReturnLockedWrite, 0);
    return kIOReturnSuccess;
  }
  if (buffer->getDirection() != kIODirectionIn) {
    return kIOReturnBadArgument;
  }
  if (!gPbamEmmcLock || !gPbamEmmcBounce) {
    return kIOReturnNotReady;
  }
  IOReturn status = kIOReturnSuccess;
  UInt64 doneBlks = 0;
  IOLockLock(gPbamEmmcLock);
  while (doneBlks < nblks) {
    UInt64 chunk = nblks - doneBlks;
    if (chunk > kPbamBounceSectors) chunk = kPbamBounceSectors;
    int rc = pbam_emmc_read_blocks(
        static_cast<uint32_t>(startLba + block + doneBlks),
        static_cast<uint32_t>(chunk),
        gPbamEmmcBounce);
    if (rc != 0) {
      status = kIOReturnIOError;
      gPbamBlkErrs++;
      break;
    }
    size_t nbytes = static_cast<size_t>(chunk * 512ULL);
    if (buffer->writeBytes(doneBlks * 512ULL, gPbamEmmcBounce, nbytes) != nbytes) {
      status = kIOReturnIOError;
      gPbamBlkErrs++;
      break;
    }
    doneBlks += chunk;
  }
  gPbamBlkReads++;
  if (gPbamBlkReads <= 32 || (gPbamBlkReads & 0xffU) == 0 || status != kIOReturnSuccess) {
    pbam_blk_mark();
  }
  IOLockUnlock(gPbamEmmcLock);
  completion->action(completion->target, completion->parameter, status, doneBlks * 512ULL);
  return kIOReturnSuccess;
}

class PbamEmmcRoot : public IOService {
  OSDeclareDefaultStructors(PbamEmmcRoot)
public:
  bool start(IOService *provider) override;
};
OSDefineMetaClassAndStructors(PbamEmmcRoot, IOService)

static uint32_t read_le32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t read_le64(const uint8_t *p)
{
  return (uint64_t)read_le32(p) | ((uint64_t)read_le32(p + 4) << 32);
}

bool PbamEmmcRoot::start(IOService *provider)
{
  if (!IOService::start(provider)) return false;
  pbam_blk_mark();
  if (!gPbamEmmcLock) gPbamEmmcLock = IOLockAlloc();
  if (!gPbamEmmcBounce) gPbamEmmcBounce = gPbamBlkBounce;
  if (!gPbamEmmcLock || !gPbamEmmcBounce) return false;
  if (!pbam_emmc_ensure_ready()) {
    gPbamBlkErrs++;
    pbam_blk_mark();
    return false;
  }
  uint8_t hdr[512];
  IOLockLock(gPbamEmmcLock);
  int rc = pbam_emmc_read_blocks(kPbamUserdataStartLba, 1U, gPbamEmmcBounce);
  if (rc == 0) memcpy(hdr, gPbamEmmcBounce, sizeof(hdr));
  IOLockUnlock(gPbamEmmcLock);
  if (rc != 0) {
    gPbamBlkErrs++;
    pbam_blk_mark();
    return false;
  }
  if (memcmp(hdr, "SHNGROOT", 8) != 0) {
    pbam_blk_mark();
    return false;
  }
  uint32_t ver = read_le32(hdr + 8);
  uint32_t cnt = read_le32(hdr + 12);
  if (ver != 1U || cnt < 1U || cnt > 3U) {
    gPbamBlkErrs++;
    pbam_blk_mark();
    return false;
  }
  for (uint32_t i = 0; i < cnt; ++i) {
    const uint8_t *ent = hdr + 24 + i * 128;
    char name[32];
    memcpy(name, ent, 32);
    name[31] = '\0';
    uint64_t offset = read_le64(ent + 32);
    uint64_t size = read_le64(ent + 40);
    uint32_t bsz = read_le32(ent + 48);
    if (bsz != 512U || (offset & 511ULL) != 0 || size < 4096ULL || (size & 511ULL) != 0) {
      gPbamBlkErrs++;
      continue;
    }
    uint64_t lba = static_cast<uint64_t>(kPbamUserdataStartLba) + (offset >> 9);
    uint64_t blocks = size >> 9;
    PbamEmmcBlockDevice *dev = new PbamEmmcBlockDevice;
    if (dev) {
      if (dev->initWindow(name, lba, blocks) && dev->attach(this)) {
        if (dev->start(this)) {
          gPbamBlkWins++;
          pbam_blk_mark();
        } else {
          dev->detach(this);
          gPbamBlkErrs++;
        }
      } else {
        gPbamBlkErrs++;
      }
      dev->release();
    }
  }
  pbam_blk_mark();
  registerService();
  return gPbamBlkWins > 0;
}

extern "C" int pbam_find_bsd_device_by_uuid(const char *uuid, char *dev_path, size_t dev_path_len)
{
  if (!uuid || !dev_path || dev_path_len < 8) return 0;
  dev_path[0] = '\0';
  const OSSymbol *uuidKey = OSSymbol::withCString("UUID");
  OSString *uuidVal = OSString::withCString(uuid);
  if (!uuidKey || !uuidVal) {
    if (uuidKey) uuidKey->release();
    if (uuidVal) uuidVal->release();
    return 0;
  }
  int found = 0;
  for (int attempt = 0; attempt < 100 && !found; ++attempt) {
    OSDictionary *match = IOService::propertyMatching(uuidKey, uuidVal);
    if (match) {
      OSIterator *iter = IOService::getMatchingServices(match);
      match->release();
      if (iter) {
        OSObject *obj = nullptr;
        while (!found && (obj = iter->getNextObject()) != nullptr) {
          IORegistryEntry *entry = OSDynamicCast(IORegistryEntry, obj);
          if (!entry) continue;
          OSObject *bsdObj = entry->copyProperty("BSD Name");
          OSString *bsdStr = OSDynamicCast(OSString, bsdObj);
          if (bsdStr && bsdStr->getLength() > 0) {
            snprintf(dev_path, dev_path_len, "/dev/%s", bsdStr->getCStringNoCopy());
            found = 1;
          }
          if (bsdObj) bsdObj->release();
        }
        iter->release();
      }
    }
    if (!found) IOSleep(50);
  }
  uuidKey->release();
  uuidVal->release();
  return found;
}
