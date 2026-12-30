// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// Host-only XNU mapping fault fixture; never include in a kernel build.
#include <stddef.h>
#include <stdint.h>
using IOReturn=int32_t;
using IOOptionBits=uint32_t;
using IODirection=uint32_t;
using IOPhysicalAddress=uint64_t;
using IOByteCount=uint64_t;
using IOVirtualAddress=uintptr_t;
constexpr IOReturn kIOReturnSuccess=0, kIOReturnBusy=-1, kIOReturnBadArgument=-2;
constexpr IOReturn kIOReturnNoResources=-3;
constexpr IODirection kIODirectionIn=1, kIODirectionInOut=3;
constexpr IOOptionBits kIOMapInhibitCache=0x100, kIOMapReadOnly=0x200;
class IOMemoryMap {
public:
 IOVirtualAddress getVirtualAddress();
 IOPhysicalAddress getPhysicalAddress();
 IOByteCount getLength();
 void release();
 void *memory=nullptr;
 IOPhysicalAddress physical=0;
 IOByteCount bytes=0;
 unsigned ordinal=0;
};
class IOMemoryDescriptor {
public:
 static IOMemoryDescriptor *withPhysicalAddress(IOPhysicalAddress,IOByteCount,IODirection);
 IOMemoryMap *map(IOOptionBits);
 void release();
 IOPhysicalAddress physical=0;
 IOByteCount bytes=0;
 IODirection direction=0;
 unsigned ordinal=0;
};
