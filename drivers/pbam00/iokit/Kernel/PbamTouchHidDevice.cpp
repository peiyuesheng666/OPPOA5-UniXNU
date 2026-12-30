// SPDX-License-Identifier: BSD-2-Clause-Patent
// PBAM00 (SDM450) sec-s6d7at0 -> 20D47 IOHIDDevice 10-finger multi-touch bridge
// with HIDDefaultBehavior, DigitizerCollectionDispatch, Touch Valid (0x47),
// normalized 0..32767 Report ID 0 (61B, no ID prefix), and non-PAC IOHIDEventDriver edge-tip (0x800) hook.
#include "OriginalHidDeviceABI.h"
#include "PbamTouchReport.h"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IORegistryEntry.h>
#include <kern/thread.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSIterator.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>

extern "C" {
extern const char pbam_panel_uuid[];
extern volatile uint32_t pbam_hid_ready;
extern volatile uint32_t pbam_hid_drv;
extern volatile uint32_t pbam_hid_reports;
extern volatile uint32_t pbam_hid_disp;
extern volatile uint32_t pbam_hid_edge;
extern volatile uint32_t pbam_hid_flags;
extern volatile uint32_t pbam_hid_rcnt;
extern volatile uint32_t pbam_hid_err;
extern volatile uint32_t pbam_hid_tune;
extern volatile uint32_t pbam_edge_err;
extern void pbam_usb_puts(const char *s);
extern volatile uint32_t pbam_mfb_begins, pbam_mfb_swaps, pbam_mfb_blits, pbam_mfb_vbl_sent;
extern volatile uint32_t pbam_ipc_bb2sb_cnt;
extern volatile uint32_t pbam_ipc_bb_user_cnt;
extern int snprintf(char *str, size_t size, const char *format, ...);
extern vm_size_t ml_nofault_copy(vm_offset_t virtsrc, vm_offset_t virtdst, vm_size_t size);
}

volatile uint32_t pbam_hid_ready = 0;
volatile uint32_t pbam_hid_drv = 0;
volatile uint32_t pbam_hid_reports = 0;
volatile uint32_t pbam_hid_disp = 0;
volatile uint32_t pbam_hid_edge = 0;
volatile uint32_t pbam_hid_flags = 0;
volatile uint32_t pbam_hid_rcnt = 0;
volatile uint32_t pbam_hid_err = 0;
// Preserve the native edge mask. v371 tagged every sample in all six
// failed gestures, including lifts. Bit 0 remains available for comparison.
volatile uint32_t pbam_hid_tune = 0x16u;
volatile uint32_t pbam_edge_err = 0u;
// Read back only registry metadata: bit 0 device, 1 interface, 2 driver.
static volatile uint32_t panelMatches = 0u;

// 10-finger 61-byte Report ID 0 Touch Screen descriptor (single report: 20D47 requires no Report ID prefix).
// Uses Touch Valid (0x47) on every finger (down or lifting) so IOHIDEventDriver treats
// contacts as fingers instead of palms; coordinates normalized 0..32767 on both axes.
#define FINGER_DESC \
  0x09, 0x22,       /* Usage (Finger) */ \
  0xa1, 0x02,       /* Collection (Logical) */ \
  0x09, 0x42,       /*   Usage (Tip Switch) */ \
  0x15, 0x00,       /*   Logical Minimum (0) */ \
  0x25, 0x01,       /*   Logical Maximum (1) */ \
  0x75, 0x01,       /*   Report Size (1) */ \
  0x95, 0x01,       /*   Report Count (1) */ \
  0x81, 0x02,       /*   Input (Data,Var,Abs) */ \
  0x09, 0x47,       /*   Usage (Touch Valid / Confidence) */ \
  0x81, 0x02,       /*   Input (Data,Var,Abs) */ \
  0x75, 0x06,       /*   Report Size (6) */ \
  0x95, 0x01,       /*   Report Count (1) */ \
  0x81, 0x03,       /*   Input (Const,Var,Abs) */ \
  0x09, 0x51,       /*   Usage (Contact Identifier) */ \
  0x75, 0x08,       /*   Report Size (8) */ \
  0x95, 0x01,       /*   Report Count (1) */ \
  0x15, 0x00,       /*   Logical Minimum (0) */ \
  0x26, 0xff, 0x00, /*   Logical Maximum (255) */ \
  0x81, 0x02,       /*   Input (Data,Var,Abs) */ \
  0x05, 0x01,       /*   Usage Page (Generic Desktop) */ \
  0x09, 0x30,       /*   Usage (X) */ \
  0x15, 0x00,       /*   Logical Minimum (0) */ \
  0x26, 0xff, 0x7f, /*   Logical Maximum (32767) */ \
  0x75, 0x10,       /*   Report Size (16) */ \
  0x95, 0x01,       /*   Report Count (1) */ \
  0x81, 0x02,       /*   Input (Data,Var,Abs) */ \
  0x09, 0x31,       /*   Usage (Y) */ \
  0x81, 0x02,       /*   Input (Data,Var,Abs) */ \
  0x05, 0x0d,       /*   Usage Page (Digitizer) */ \
  0xc0              /* End Collection */

static const uint8_t kPbamTouchReportDescriptor[] = {
  0x05, 0x0d,       /* Usage Page (Digitizer) */
  0x09, 0x04,       /* Usage (Touch Screen) */
  0xa1, 0x01,       /* Collection (Application) */
  FINGER_DESC, FINGER_DESC, FINGER_DESC, FINGER_DESC, FINGER_DESC,
  FINGER_DESC, FINGER_DESC, FINGER_DESC, FINGER_DESC, FINGER_DESC,
  0x09, 0x54,       /*   Usage (Contact Count) */
  0x75, 0x08,       /*   Report Size (8) */
  0x95, 0x01,       /*   Report Count (1) */
  0x15, 0x00,       /*   Logical Minimum (0) */
  0x26, 0xff, 0x00, /*   Logical Maximum (255) */
  0x81, 0x02,       /*   Input (Data,Var,Abs) */
  0xc0              /* End Collection */
};
#undef FINGER_DESC

// Non-PAC arm64 IOHIDEventDriver::dispatchEvent vtable wrapper for 20D47.
// Marks touches beginning near screen edges with kIOHIDDigitizerEventFromEdgeTip (0x800)
// so SpringBoard recognizes Home Bar swipe-up unlock and fluid edge gestures.
namespace pbam_edge {
enum {
  kSlots = 256,
  kDispatch = 198,
  kGetType = 18,
  kGetInteger = 23,
  kSetInteger = 24,
  kGetFixed = 25,
  kContacts = 256,
};
enum : uint32_t {
  kDigitizer = 11,
  kX = 0xB0000,
  kY = 0xB0001,
  kType = 0xB0004,
  kIndex = 0xB0005,
  kIdentity = 0xB0006,
  kMask = 0xB0007,
  kInRange = 0xB0008,
  kTouch = 0xB0009,
  kChildMask = 0xB0018,
  kDisplayIntegrated = 0xB0019,
  kMaskTouch = 2,
  kFromEdgeTip = 0x800,
  kTransducerHand = 3,
};
static constexpr int32_t kEdgeX = 48 * 65536 / 720;
static constexpr int32_t kEdgeY = 140 * 65536 / 1520;

static uintptr_t vtableCopy[kSlots];
static uintptr_t *originalVtable = nullptr;
static uintptr_t originalDispatch = 0;
static bool fromEdge[kContacts];

template <typename Ret, typename... Args>
static inline Ret vcall(void *object, unsigned slot, Args... args) {
  auto fn = reinterpret_cast<Ret (*)(void *, Args...)>(
      (*reinterpret_cast<uintptr_t **>(object))[slot]);
  return fn(object, args...);
}

static bool markChild(void *child, uint32_t *outMask) {
  if (vcall<uint32_t, IOOptionBits>(child, kGetType, 0) != kDigitizer) {
    if (outMask) *outMask = 0u;
    return false;
  }
  const uint32_t index = static_cast<uint32_t>(
      vcall<int32_t, uint32_t, IOOptionBits>(child, kGetInteger, kIndex, 0));
  if (index >= kContacts) {
    if (outMask) *outMask = 0u;
    return false;
  }
  const uint32_t mask = static_cast<uint32_t>(
      vcall<int32_t, uint32_t, IOOptionBits>(child, kGetInteger, kMask, 0));
  const bool touch =
      vcall<int32_t, uint32_t, IOOptionBits>(child, kGetInteger, kTouch, 0) != 0;
  if ((mask & kMaskTouch) && touch) {
    const int32_t x = vcall<int32_t, uint32_t, IOOptionBits>(child, kGetFixed, kX, 0);
    const int32_t y = vcall<int32_t, uint32_t, IOOptionBits>(child, kGetFixed, kY, 0);
    fromEdge[index] = (x < kEdgeX || x > 65536 - kEdgeX ||
                       y < kEdgeY || y > 65536 - kEdgeY);
  }
  const uint32_t tune = pbam_hid_tune;
  const bool edged = ((tune & 0x08u) != 0u) || (((tune & 0x01u) != 0u) && fromEdge[index]);
  uint32_t newMask = edged ? (mask | kFromEdgeTip) : mask;
  if (edged) {
    if ((mask & kFromEdgeTip) == 0u) {
      pbam_hid_edge = pbam_hid_edge + 1u;
    }
    vcall<void, uint32_t, int32_t, IOOptionBits>(
        child, kSetInteger, kMask, static_cast<int32_t>(newMask), 0);
  }
  if (tune & 0x02u) {
    vcall<void, uint32_t, int32_t, IOOptionBits>(
        child, kSetInteger, kDisplayIntegrated, 1, 0);
  }
  if (!touch && (mask & kMaskTouch)) {
    fromEdge[index] = false;
  }
  if (outMask) *outMask = newMask;
  return edged;
}

static void dispatch(IOService *self, OSObject *event, IOOptionBits options) {
  pbam_hid_disp = pbam_hid_disp + 1u;
  if (event && vcall<uint32_t, IOOptionBits>(event, kGetType, 0) == kDigitizer) {
    const uint32_t tune = pbam_hid_tune;
    if (tune & 0x02u) {
      vcall<void, uint32_t, int32_t, IOOptionBits>(
          event, kSetInteger, kDisplayIntegrated, 1, 0);
    }
    OSArray *children = *reinterpret_cast<OSArray **>(
        reinterpret_cast<uint8_t *>(event) + 24);
    uint32_t nch = 0u, cmOr = 0u;
    if (children && OSDynamicCast(OSArray, children) && children->getCount()) {
      nch = children->getCount();
      bool any = false;
      for (unsigned i = 0; i < nch; ++i) {
        OSObject *child = children->getObject(i);
        if (child && child->metaCast("IOHIDEvent")) {
          uint32_t cm = 0u;
          any |= markChild(child, &cm);
          cmOr |= cm;
        }
      }
      if (tune & 0x04u) {
        vcall<void, uint32_t, int32_t, IOOptionBits>(
            event, kSetInteger, kType, kTransducerHand, 0);
      }
      if (tune & 0x10u) {
        vcall<void, uint32_t, int32_t, IOOptionBits>(
            event, kSetInteger, kChildMask, static_cast<int32_t>(cmOr), 0);
      }
      if (any) {
        const uint32_t mask = static_cast<uint32_t>(
            vcall<int32_t, uint32_t, IOOptionBits>(event, kGetInteger, kMask, 0));
        vcall<void, uint32_t, int32_t, IOOptionBits>(
            event, kSetInteger, kMask, static_cast<int32_t>(mask | kFromEdgeTip), 0);
      }
    } else if (!children) {
      markChild(event, &cmOr);
    }
    if (tune & 0x20u) {
      const uint32_t *evData = *reinterpret_cast<const uint32_t *const *>(
          reinterpret_cast<const uint8_t *>(event) + 16);
      if (evData) {
        char evln[224];
        snprintf(evln, sizeof(evln), "[EV] opt=0x%x t=%u m=0x%x cm=0x%x nch=%u "
                 "dispatch=%u swaps=%u blits=%u vbl=%u bb2sb=%u panel=0x%x begins=%u\n",
                 evData[2], evData[8], evData[10], evData[11], nch,
                 pbam_hid_disp, pbam_mfb_swaps, pbam_mfb_blits, pbam_mfb_vbl_sent,
                 pbam_ipc_bb2sb_cnt, panelMatches, pbam_mfb_begins);
        pbam_usb_puts(evln);
      }
      if (children && nch > 0u) {
        uint32_t clim = nch < 4u ? nch : 4u;
        for (uint32_t ci = 0; ci < clim; ci++) {
          OSObject *child = children->getObject(ci);
          if (!child || !child->metaCast("IOHIDEvent")) continue;
          const uint32_t *cd = *reinterpret_cast<const uint32_t *const *>(
              reinterpret_cast<const uint8_t *>(child) + 16);
          uint32_t copt = cd ? cd[2] : 0u;
          uint32_t eventType = vcall<uint32_t, IOOptionBits>(child, kGetType, 0);
          int32_t transducer = vcall<int32_t, uint32_t, IOOptionBits>(child, kGetInteger, kType, 0);
          int32_t cidx = vcall<int32_t, uint32_t, IOOptionBits>(child, kGetInteger, kIndex, 0);
          int32_t cid = vcall<int32_t, uint32_t, IOOptionBits>(child, kGetInteger, kIdentity, 0);
          int32_t cx = vcall<int32_t, uint32_t, IOOptionBits>(child, kGetFixed, kX, 0);
          int32_t cy = vcall<int32_t, uint32_t, IOOptionBits>(child, kGetFixed, kY, 0);
          int32_t ctch = vcall<int32_t, uint32_t, IOOptionBits>(child, kGetInteger, kTouch, 0);
          int32_t crng = vcall<int32_t, uint32_t, IOOptionBits>(child, kGetInteger, kInRange, 0);
          uint32_t cm = static_cast<uint32_t>(
              vcall<int32_t, uint32_t, IOOptionBits>(child, kGetInteger, kMask, 0));
          char chln[160];
          snprintf(chln, sizeof(chln),
                   "[CH%u] opt=0x%x event=%u transducer=%d idx=%d id=%d x=0x%x y=0x%x tch=%d rng=%d m=0x%x\n",
                   ci, copt, eventType, transducer, cidx, cid, (unsigned)cx, (unsigned)cy, ctch, crng, cm);
          pbam_usb_puts(chln);
        }
      }
    }
  }
  reinterpret_cast<void (*)(IOService *, OSObject *, IOOptionBits)>(originalDispatch)(
      self, event, options);
}

static void install(IORegistryEntry *driver) {
  if (!driver) {
    pbam_edge_err = 1u;
    return;
  }
  const OSMetaClass *meta = driver->getMetaClass();
  const char *name = meta ? meta->getClassName() : nullptr;
  if (!name || strcmp(name, "IOHIDEventDriver") != 0) {
    pbam_edge_err = 2u;
    return;
  }
  if (*(reinterpret_cast<volatile uint8_t *>(driver) + 184) == 0u) {
    pbam_edge_err = 4u;
    return;
  }
  uintptr_t *table = *reinterpret_cast<uintptr_t **>(driver);
  if (originalDispatch != 0u) {
    if (table == vtableCopy) {
      pbam_edge_err = 0u;
      return;
    }
    if (table == originalVtable) {
      __asm__ volatile("dmb ish" ::: "memory");
      *reinterpret_cast<uintptr_t **>(driver) = vtableCopy;
      pbam_edge_err = 0u;
      return;
    }
    pbam_edge_err = 5u;
    return;
  }
  if (!table || table == vtableCopy || table[kDispatch] < 0xfffffff000000000ULL) {
    pbam_edge_err = 3u;
    return;
  }
  memcpy(vtableCopy, table, kSlots * sizeof(uintptr_t));
  originalVtable = table;
  originalDispatch = vtableCopy[kDispatch];
  vtableCopy[kDispatch] = reinterpret_cast<uintptr_t>(&dispatch);
  __asm__ volatile("dmb ish" ::: "memory");
  *reinterpret_cast<uintptr_t **>(driver) = vtableCopy;
  pbam_edge_err = 0u;
}
} // namespace pbam_edge

static IORegistryEntry *findEventDriver(IORegistryEntry *parent, unsigned depth) {
  if (!parent || !depth) {
    return nullptr;
  }
  OSIterator *it = parent->getChildIterator(gIOServicePlane);
  if (!it) {
    return nullptr;
  }
  IORegistryEntry *found = nullptr;
  while (OSObject *child = it->getNextObject()) {
    IORegistryEntry *entry = OSDynamicCast(IORegistryEntry, child);
    if (!entry) {
      continue;
    }
    const OSMetaClass *meta = entry->getMetaClass();
    const char *cname = meta ? meta->getClassName() : nullptr;
    found = (cname && strcmp(cname, "IOHIDEventDriver") == 0)
                ? entry
                : findEventDriver(entry, depth - 1);
    if (found) {
      break;
    }
  }
  it->release();
  return found;
}

static bool hasPropBoolTrue(IORegistryEntry *entry, const char *key) {
  OSObject *v = entry->copyProperty(key);
  bool ok = (v == kOSBooleanTrue);
  OSSafeReleaseNULL(v);
  return ok;
}

static bool hasPropU32(IORegistryEntry *entry, const char *key, uint32_t want) {
  OSObject *v = entry->copyProperty(key);
  OSNumber *n = OSDynamicCast(OSNumber, v);
  bool ok = (n && n->unsigned32BitValue() == want);
  OSSafeReleaseNULL(v);
  return ok;
}

static bool matchesPanel(IORegistryEntry *entry) {
  OSObject *value = entry->copyProperty("displayUUID");
  OSString *uuid = OSDynamicCast(OSString, value);
  bool match = uuid && uuid->isEqualTo(pbam_panel_uuid);
  OSSafeReleaseNULL(value);
  return match;
}

static bool hasDigitizerProps(IORegistryEntry *driver) {
  if (!hasPropBoolTrue(driver, "Built-In") ||
      !hasPropBoolTrue(driver, "DisplayIntegrated") ||
      !hasPropU32(driver, "PrimaryUsagePage", 0x0du) ||
      !hasPropU32(driver, "PrimaryUsage", 4u)) {
    return false;
  }
  if (IORegistryEntry *iface = driver->getParentEntry(gIOServicePlane)) {
    if (!hasPropBoolTrue(iface, "Built-In") ||
        !hasPropBoolTrue(iface, "DisplayIntegrated") ||
        !hasPropU32(iface, "PrimaryUsagePage", 0x0du) ||
        !hasPropU32(iface, "PrimaryUsage", 4u)) {
      return false;
    }
  }
  return true;
}

class PbamTouchHidDevice;
static PbamTouchHidDevice *g_touch_hid = nullptr;
static IOLock *g_hid_lock = nullptr;

static void refreshHidFlags(IORegistryEntry *driver) {
  uint32_t fl = 0u;
  if (hasPropBoolTrue(driver, "Built-In")) fl |= 0x01u;
  if (OSObject *ss = driver->copyProperty("HIDServiceSupport")) {
    fl |= 0x02u;
    ss->release();
  }
  if (IOService *svc = OSDynamicCast(IOService, driver)) {
    if (svc->isOpen()) fl |= 0x04u;
  }
  if (*(reinterpret_cast<volatile uint8_t *>(driver) + 184) != 0u) fl |= 0x08u;
  if (IORegistryEntry *iface = driver->getParentEntry(gIOServicePlane)) {
    if (hasPropBoolTrue(iface, "Built-In")) fl |= 0x10u;
    if (*reinterpret_cast<void *const *>(reinterpret_cast<const uint8_t *>(iface) + 152) != nullptr) {
      fl |= 0x20u;
    }
  }
  const uint8_t *drv_res =
      *reinterpret_cast<const uint8_t *const *>(reinterpret_cast<const uint8_t *>(driver) + 256);
  if (drv_res) {
    if (*reinterpret_cast<void *const *>(drv_res + 80) != nullptr) fl |= 0x40u;
    if (*(drv_res + 105) != 0u) fl |= 0x80u;
  }
  pbam_hid_flags = fl;
  if (g_touch_hid) {
    pbam_hid_rcnt = *reinterpret_cast<const uint32_t *>(
        reinterpret_cast<const uint8_t *>(g_touch_hid) + 180);
  }
}

static void publishDigitizer(IORegistryEntry *driver) {
  driver->setProperty("displayUUID", pbam_panel_uuid);
  driver->setProperty("Built-In", kOSBooleanTrue);
  driver->setProperty("DisplayIntegrated", kOSBooleanTrue);
  driver->setProperty("PrimaryUsagePage", 0x0dULL, 32);
  driver->setProperty("PrimaryUsage", 4ULL, 32);
  if (IORegistryEntry *iface = driver->getParentEntry(gIOServicePlane)) {
    iface->setProperty("displayUUID", pbam_panel_uuid);
    iface->setProperty("Built-In", kOSBooleanTrue);
    iface->setProperty("DisplayIntegrated", kOSBooleanTrue);
    iface->setProperty("PrimaryUsagePage", 0x0dULL, 32);
    iface->setProperty("PrimaryUsage", 4ULL, 32);
  }
}

class PbamTouchHidDevice : public IOHIDDevice {
  OSDeclareDefaultStructors(PbamTouchHidDevice)
public:
  bool handleStart(IOService *provider) override;
  OSString *newTransportString(void) const override;
  OSString *newProductString(void) const override;
  IOReturn newReportDescriptor(IOMemoryDescriptor **descriptor) const override;
};

static const OSMetaClass * const kPbamIOHIDDeviceMetaClass =
    reinterpret_cast<const OSMetaClass *>(0xfffffff00ba5d7a0ULL);
PbamTouchHidDevice::MetaClass::MetaClass()
    : OSMetaClass("PbamTouchHidDevice", kPbamIOHIDDeviceMetaClass, sizeof(PbamTouchHidDevice)) {}
PbamTouchHidDevice::MetaClass PbamTouchHidDevice::gMetaClass;
const OSMetaClass * const PbamTouchHidDevice::metaClass = &PbamTouchHidDevice::gMetaClass;
const OSMetaClass * const PbamTouchHidDevice::superClass = kPbamIOHIDDeviceMetaClass;
PbamTouchHidDevice::PbamTouchHidDevice(const OSMetaClass *meta) : IOHIDDevice(meta) {}
PbamTouchHidDevice::~PbamTouchHidDevice() {}
const OSMetaClass *PbamTouchHidDevice::getMetaClass() const { return &gMetaClass; }
OSDefineDefaultStructors(PbamTouchHidDevice, IOHIDDevice)

bool PbamTouchHidDevice::handleStart(IOService *provider __unused) {
  return true;
}

OSString *PbamTouchHidDevice::newTransportString(void) const {
  return OSString::withCString("I2C");
}

OSString *PbamTouchHidDevice::newProductString(void) const {
  return OSString::withCString("PBAM00 Touchscreen");
}

IOReturn PbamTouchHidDevice::newReportDescriptor(IOMemoryDescriptor **descriptor) const {
  if (!descriptor) {
    return kIOReturnBadArgument;
  }
  IOBufferMemoryDescriptor *buf = IOBufferMemoryDescriptor::withBytes(
      kPbamTouchReportDescriptor, sizeof(kPbamTouchReportDescriptor), kIODirectionNone);
  if (!buf) {
    return kIOReturnNoMemory;
  }
  *descriptor = buf;
  return kIOReturnSuccess;
}

static void pbam_hid_guard_thread(void *context, wait_result_t wr __unused) {
  IORegistryEntry *device = static_cast<IORegistryEntry *>(context);
  unsigned fastUntil = 180000u;
  unsigned elapsed = 0u;
  for (;;) {
    unsigned step = (elapsed < fastUntil) ? 5u : 50u;
    if (IORegistryEntry *drv = findEventDriver(device, 4)) {
      if (g_hid_lock) {
        IOLockLock(g_hid_lock);
        if (!pbam_edge::originalDispatch ||
            (*reinterpret_cast<uintptr_t **>(drv) != pbam_edge::vtableCopy)) {
          pbam_edge::install(drv);
        }
        if (!pbam_hid_drv) {
          publishDigitizer(drv);
          pbam_hid_drv = 1u;
        } else if (!hasDigitizerProps(drv)) {
          publishDigitizer(drv);
        }
        // Sample off the report path. A match does not prove UI delivery.
        IORegistryEntry *iface = drv->getParentEntry(gIOServicePlane);
        panelMatches = (matchesPanel(device) ? 1u : 0u) |
                       (iface && matchesPanel(iface) ? 2u : 0u) |
                       (matchesPanel(drv) ? 4u : 0u);
        refreshHidFlags(drv);
        IOLockUnlock(g_hid_lock);
      }
      IOService *svc = OSDynamicCast(IOService, drv);
      if (fastUntil == 180000u && svc && (svc->getState() & kIOServiceRegisteredState) &&
          elapsed + 10000u < fastUntil) {
        fastUntil = elapsed + 10000u;
      }
    }
    IOSleep(step);
    elapsed += step;
  }
}

extern "C" int pbam_touch_hid_start(void) {
  if (pbam_hid_ready && g_touch_hid) {
    return 0;
  }
  if (!g_hid_lock) {
    g_hid_lock = IOLockAlloc();
  }
  if (!g_hid_lock) {
    pbam_hid_err = 0x101u;
    return -1;
  }
  IOService *parent = IOService::getResourceService();
  if (!parent) {
    parent = IOService::getPlatform();
  }
  if (!parent) {
    pbam_hid_err = 0x103u;
    return -3;
  }

  PbamTouchHidDevice *dev = new PbamTouchHidDevice;
  if (!dev) {
    pbam_hid_err = 0x104u;
    return -4;
  }

  OSDictionary *props = OSDictionary::withCapacity(16);
  OSArray *pairs = OSArray::withCapacity(1);
  OSDictionary *pair = OSDictionary::withCapacity(2);
  if (!props || !pairs || !pair) {
    OSSafeReleaseNULL(pair);
    OSSafeReleaseNULL(pairs);
    OSSafeReleaseNULL(props);
    dev->release();
    pbam_hid_err = 0x105u;
    return -5;
  }

  auto setNum = [](OSDictionary *d, const char *k, uint32_t v) {
    if (OSNumber *n = OSNumber::withNumber(v, 32)) {
      d->setObject(k, n);
      n->release();
    }
  };
  auto setStr = [](OSDictionary *d, const char *k, const char *v) {
    if (OSString *s = OSString::withCString(v)) {
      d->setObject(k, s);
      s->release();
    }
  };

  setStr(props, "displayUUID", pbam_panel_uuid);
  setStr(props, "Transport", "I2C");
  setStr(props, "Product", "PBAM00 Touchscreen");
  setNum(props, "VendorID", 0x04e8u);
  setNum(props, "ProductID", 0x7a70u);
  setNum(props, "PrimaryUsagePage", 0x0du);
  setNum(props, "PrimaryUsage", 0x04u);
  props->setObject("HIDDefaultBehavior", kOSBooleanTrue);
  props->setObject("DigitizerCollectionDispatch", kOSBooleanTrue);
  props->setObject("Built-In", kOSBooleanTrue);
  props->setObject("DisplayIntegrated", kOSBooleanTrue);
  setNum(pair, "DeviceUsagePage", 0x0du);
  setNum(pair, "DeviceUsage", 0x04u);
  pairs->setObject(pair);
  pair->release();
  props->setObject("DeviceUsagePairs", pairs);
  pairs->release();

  bool ok = dev->init(props);
  props->release();
  if (!ok) {
    dev->release();
    pbam_hid_err = 0x106u;
    return -6;
  }
  if (!dev->attach(parent)) {
    dev->release();
    pbam_hid_err = 0x107u;
    return -7;
  }
  if (!dev->start(parent)) {
    dev->detach(parent);
    dev->release();
    pbam_hid_err = 0x108u;
    return -8;
  }

  g_touch_hid = dev;
  pbam_hid_ready = 1u;
  pbam_hid_err = 0u;
  if (IORegistryEntry *drv = findEventDriver(g_touch_hid, 4)) {
    pbam_edge::install(drv);
    publishDigitizer(drv);
    pbam_hid_drv = 1u;
  }
  thread_t th = THREAD_NULL;
  if (kernel_thread_start(pbam_hid_guard_thread, g_touch_hid, &th) == KERN_SUCCESS) {
    thread_deallocate(th);
  }
  return 0;
}

static void submitReport(const uint8_t *report61, const char *source) {
  if (!pbam_hid_ready || !g_touch_hid || !g_hid_lock || !report61) {
    return;
  }
  IOLockLock(g_hid_lock);
  if (IORegistryEntry *drv = findEventDriver(g_touch_hid, 4)) {
    if (!pbam_edge::originalDispatch ||
        (*reinterpret_cast<uintptr_t **>(drv) != pbam_edge::vtableCopy)) {
      pbam_edge::install(drv);
    }
    if (!pbam_hid_drv) {
      publishDigitizer(drv);
      pbam_hid_drv = 1u;
    } else if (!hasDigitizerProps(drv)) {
      publishDigitizer(drv);
    }
    refreshHidFlags(drv);
  }
  IOBufferMemoryDescriptor *buf =
      IOBufferMemoryDescriptor::withBytes(report61, 61, kIODirectionNone);
  if (buf) {
    if (pbam_hid_tune & 0x20u) {
      // Count includes a lifting finger. Do not infer it from child events.
      char line[128];
      snprintf(line, sizeof(line), "[RPT] src=%s count=%u first_id=%u flags=%u before=%u\n",
               source, report61[60], report61[1], report61[0], pbam_hid_reports);
      pbam_usb_puts(line);
    }
    IOReturn rc = g_touch_hid->handleReport(buf, 0 /* kIOHIDReportTypeInput */, 0);
    buf->release();
    if (rc == kIOReturnSuccess) {
      pbam_hid_reports = pbam_hid_reports + 1u;
    } else {
      pbam_hid_err = static_cast<uint32_t>(rc);
    }
  } else {
    pbam_hid_err = 0x201u;
  }
  IOLockUnlock(g_hid_lock);
}

extern "C" void pbam_touch_hid_emit(const uint8_t *report61) {
  submitReport(report61, "sec");
}

static void injectReport(const uint8_t *report61) {
  submitReport(report61, "injected");
}

static bool safe_read64(uint64_t addr, uint64_t *out) {
  if (addr < 0xffffff8000000000ULL) return false;
  return ml_nofault_copy(static_cast<vm_offset_t>(addr),
                         reinterpret_cast<vm_offset_t>(out), 8) == 8;
}

static bool safe_read32(uint64_t addr, uint32_t *out) {
  if (addr < 0xffffff8000000000ULL) return false;
  return ml_nofault_copy(static_cast<vm_offset_t>(addr),
                         reinterpret_cast<vm_offset_t>(out), 4) == 4;
}

static void dump_elem_info(const char *label, uint64_t elem) {
  char ln[192];
  uint64_t vt = 0;
  if (!safe_read64(elem, &vt) || !vt) {
    snprintf(ln, sizeof(ln), "  %s=0x%llx <bad vt>\n", label, (unsigned long long)elem);
    pbam_usb_puts(ln);
    return;
  }
  uint64_t fn_up = 0, fn_u = 0, fn_rid = 0, fn_ts = 0, fn_val = 0;
  (void)safe_read64(vt + 248u, &fn_up);
  (void)safe_read64(vt + 256u, &fn_u);
  (void)safe_read64(vt + 328u, &fn_rid);
  (void)safe_read64(vt + 344u, &fn_ts);
  (void)safe_read64(vt + 352u, &fn_val);
  uint32_t up = fn_up ? reinterpret_cast<uint32_t (*)(uint64_t)>(fn_up)(elem) : 0xffffffffu;
  uint32_t u = fn_u ? reinterpret_cast<uint32_t (*)(uint64_t)>(fn_u)(elem) : 0xffffffffu;
  uint32_t rid = fn_rid ? reinterpret_cast<uint32_t (*)(uint64_t)>(fn_rid)(elem) : 0xffffffffu;
  uint64_t ts = fn_ts ? reinterpret_cast<uint64_t (*)(uint64_t)>(fn_ts)(elem) : 0ULL;
  uint32_t val = fn_val ? reinterpret_cast<uint32_t (*)(uint64_t)>(fn_val)(elem) : 0xffffffffu;
  snprintf(ln, sizeof(ln), "  %s=0x%llx up=0x%x u=0x%x rid=%u ts=0x%llx val=%u\n",
           label, (unsigned long long)elem, up, u, rid, (unsigned long long)ts, val);
  pbam_usb_puts(ln);
}

extern "C" void pbam_hid_debug_dump(void) {
  char ln[220];
  if (!g_touch_hid || !g_hid_lock) {
    pbam_usb_puts("[HIDDBG] g_touch_hid or lock is NULL\n");
    return;
  }
  IOLockLock(g_hid_lock);
  uint64_t dev = reinterpret_cast<uint64_t>(g_touch_hid);
  uint32_t rdy176 = 0, rcnt180 = 0;
  uint64_t res200 = 0, res_p8 = 0, clients = 0, pool88 = 0;
  (void)safe_read32(dev + 176u, &rdy176);
  (void)safe_read32(dev + 180u, &rcnt180);
  (void)safe_read64(dev + 200u, &res200);
  if (res200) {
    (void)safe_read64(res200 + 8u, &res_p8);
    (void)safe_read64(res200 + 32u, &clients);
    (void)safe_read64(res200 + 88u, &pool88);
  }
  uint32_t cli_cnt = 0;
  if (clients) {
    OSArray *ca = OSDynamicCast(OSArray, reinterpret_cast<OSObject *>(clients));
    if (ca) cli_cnt = ca->getCount();
  }
  snprintf(ln, sizeof(ln),
           "[HIDDBG] dev=0x%llx rdy176=%u rcnt180=%u res200=0x%llx p8=0x%llx cli=0x%llx(n=%u) pool88=0x%llx\n",
           (unsigned long long)dev, rdy176 & 0xffu, rcnt180,
           (unsigned long long)res200, (unsigned long long)res_p8,
           (unsigned long long)clients, cli_cnt, (unsigned long long)pool88);
  pbam_usb_puts(ln);

  IORegistryEntry *drv = findEventDriver(g_touch_hid, 4);
  if (!drv) {
    pbam_usb_puts("[HIDDBG] drv=NULL\n");
    IOLockUnlock(g_hid_lock);
    return;
  }
  if (IORegistryEntry *if_ent = drv->getParentEntry(gIOServicePlane)) {
    uint64_t ifp = reinterpret_cast<uint64_t>(if_ent);
    uint64_t act152 = 0, ctx160 = 0, tgt168 = 0, ires = 0, ires_p8 = 0;
    (void)safe_read64(ifp + 152u, &act152);
    (void)safe_read64(ifp + 160u, &ctx160);
    (void)safe_read64(ifp + 168u, &tgt168);
    (void)safe_read64(ifp + 256u, &ires);
    if (ires) (void)safe_read64(ires + 8u, &ires_p8);
    snprintf(ln, sizeof(ln),
             "[HIDDBG] iface=0x%llx act152=0x%llx ctx160=0x%llx tgt168=0x%llx res256=0x%llx p8=0x%llx\n",
             (unsigned long long)ifp, (unsigned long long)act152,
             (unsigned long long)ctx160, (unsigned long long)tgt168,
             (unsigned long long)ires, (unsigned long long)ires_p8);
    pbam_usb_puts(ln);
  }
  uint64_t drvp = reinterpret_cast<uint64_t>(drv);
  uint32_t rdy184 = 0, dcd105 = 0, is_open = 0;
  uint64_t dres = 0, dig80 = 0, xduc88 = 0, cc96 = 0;
  (void)safe_read32(drvp + 184u, &rdy184);
  if (IOService *svc = OSDynamicCast(IOService, drv)) {
    is_open = svc->isOpen() ? 1u : 0u;
  }
  (void)safe_read64(drvp + 256u, &dres);
  if (dres) {
    (void)safe_read64(dres + 80u, &dig80);
    (void)safe_read64(dres + 88u, &xduc88);
    (void)safe_read64(dres + 96u, &cc96);
    (void)safe_read32(dres + 105u, &dcd105);
  }
  uint32_t dig_cnt = 0;
  OSArray *dig_arr = dig80 ? OSDynamicCast(OSArray, reinterpret_cast<OSObject *>(dig80)) : nullptr;
  if (dig_arr) dig_cnt = dig_arr->getCount();
  snprintf(ln, sizeof(ln),
           "[HIDDBG] drv=0x%llx rdy184=%u open=%u res256=0x%llx dig80=0x%llx(n=%u) xduc88=0x%llx cc96=0x%llx dcd105=%u\n",
           (unsigned long long)drvp, rdy184 & 0xffu, is_open,
           (unsigned long long)dres, (unsigned long long)dig80, dig_cnt,
           (unsigned long long)xduc88, (unsigned long long)cc96, dcd105 & 0xffu);
  pbam_usb_puts(ln);
  auto dump_props = [&](const char *tag, IORegistryEntry *e) {
    int bi = hasPropBoolTrue(e, "Built-In") ? 1 : 0;
    int di = hasPropBoolTrue(e, "DisplayIntegrated") ? 1 : 0;
    OSObject *opup = e->copyProperty("PrimaryUsagePage");
    OSObject *opu = e->copyProperty("PrimaryUsage");
    OSObject *ori = e->copyProperty("ReportInterval");
    OSObject *ouuid = e->copyProperty("displayUUID");
    OSNumber *npup = OSDynamicCast(OSNumber, opup);
    OSNumber *npu = OSDynamicCast(OSNumber, opu);
    OSNumber *nri = OSDynamicCast(OSNumber, ori);
    OSString *suuid = OSDynamicCast(OSString, ouuid);
    snprintf(ln, sizeof(ln),
             "[HIDPROP] %s bi=%d di=%d pup=0x%x pu=0x%x ri=%u uuid=%s\n",
             tag, bi, di,
             npup ? npup->unsigned32BitValue() : 0xffffffffu,
             npu ? npu->unsigned32BitValue() : 0xffffffffu,
             nri ? nri->unsigned32BitValue() : 0xffffffffu,
             suuid ? suuid->getCStringNoCopy() : (ouuid ? "<non-str>" : "nil"));
    pbam_usb_puts(ln);
    OSSafeReleaseNULL(opup);
    OSSafeReleaseNULL(opu);
    OSSafeReleaseNULL(ori);
    OSSafeReleaseNULL(ouuid);
  };
  dump_props("drv", drv);
  if (IORegistryEntry *if_ent2 = drv->getParentEntry(gIOServicePlane)) {
    dump_props("iface", if_ent2);
  }

  uint64_t drv_vt = 0;
  (void)safe_read64(drvp, &drv_vt);
  snprintf(ln, sizeof(ln),
           "[HIDDBG] edge drv_vt=0x%llx copy=0x%llx orig=0x%llx err=%u tune=0x%x disp=%u edge=%u\n",
           (unsigned long long)drv_vt,
           (unsigned long long)reinterpret_cast<uintptr_t>(pbam_edge::vtableCopy),
           (unsigned long long)pbam_edge::originalDispatch,
           pbam_edge_err, pbam_hid_tune, pbam_hid_disp, pbam_hid_edge);
  pbam_usb_puts(ln);

  if (cc96) dump_elem_info("cc96", cc96);
  if (dig_arr) {
    uint32_t limit = dig_cnt < 3u ? dig_cnt : 3u;
    for (uint32_t i = 0; i < limit; i++) {
      OSObject *col_obj = dig_arr->getObject(i);
      uint64_t col = reinterpret_cast<uint64_t>(col_obj);
      uint64_t ch_ptr = 0;
      (void)safe_read64(col + 16u, &ch_ptr);
      OSArray *ch_arr = ch_ptr ? OSDynamicCast(OSArray, reinterpret_cast<OSObject *>(ch_ptr)) : nullptr;
      uint32_t ch_cnt = ch_arr ? ch_arr->getCount() : 0u;
      snprintf(ln, sizeof(ln), "  dig[%u]=0x%llx children=0x%llx(n=%u)\n",
               i, (unsigned long long)col, (unsigned long long)ch_ptr, ch_cnt);
      pbam_usb_puts(ln);
      if (ch_arr) {
        uint32_t clim = ch_cnt < 8u ? ch_cnt : 8u;
        for (uint32_t j = 0; j < clim; j++) {
          char lbl[24];
          snprintf(lbl, sizeof(lbl), "ch[%u]", j);
          dump_elem_info(lbl, reinterpret_cast<uint64_t>(ch_arr->getObject(j)));
        }
      }
    }
  }
  IOLockUnlock(g_hid_lock);
}

extern "C" void pbam_hid_inject_swipe(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) {
  char ln[160];
  uint32_t r0 = pbam_hid_reports, d0 = pbam_hid_disp, e0 = pbam_hid_edge, x_err0 = pbam_hid_err;
  uint32_t b0 = pbam_ipc_bb2sb_cnt, u0 = pbam_ipc_bb_user_cnt;
  PbamTouchReport gesture = {};
  for (uint32_t step = 0; step <= 20u; step++) {
    uint32_t px = (x0 * (20u - step) + x1 * step) / 20u;
    uint32_t py = (y0 * (20u - step) + y1 * step) / 20u;
    gesture.update(1, !step ? 1 : step == 20 ? 3 : 2, px, py, injectReport);
    gesture.flush(injectReport);
    IOSleep(16);
  }
  snprintf(ln, sizeof(ln),
           "[SWIPE] (%u,%u)->(%u,%u) rpt:%u->%u disp:%u->%u edge:%u->%u err:0x%x->0x%x bb2sb:%u->%u bbu:%u->%u\n",
           x0, y0, x1, y1, r0, pbam_hid_reports, d0, pbam_hid_disp,
           e0, pbam_hid_edge, x_err0, pbam_hid_err,
           b0, pbam_ipc_bb2sb_cnt, u0, pbam_ipc_bb_user_cnt);
  pbam_usb_puts(ln);
}

extern "C" void pbam_hid_inject_tap(uint32_t x, uint32_t y) {
  char ln[160];
  uint32_t r0 = pbam_hid_reports, d0 = pbam_hid_disp, e0 = pbam_hid_edge, x_err0 = pbam_hid_err;
  uint32_t b0 = pbam_ipc_bb2sb_cnt, u0 = pbam_ipc_bb_user_cnt;
  PbamTouchReport gesture = {};
  for (uint32_t step = 0; step <= 4u; step++) {
    gesture.update(1, !step ? 1 : step == 4 ? 3 : 2, x, y, injectReport);
    gesture.flush(injectReport);
    IOSleep(16);
  }
  snprintf(ln, sizeof(ln),
           "[TAP] (%u,%u) rpt:%u->%u disp:%u->%u edge:%u->%u err:0x%x->0x%x bb2sb:%u->%u bbu:%u->%u\n",
           x, y, r0, pbam_hid_reports, d0, pbam_hid_disp,
           e0, pbam_hid_edge, x_err0, pbam_hid_err,
           b0, pbam_ipc_bb2sb_cnt, u0, pbam_ipc_bb_user_cnt);
  pbam_usb_puts(ln);
}
