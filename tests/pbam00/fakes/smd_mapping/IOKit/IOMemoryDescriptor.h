// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// Host-only fault fixture, never part of a kernel include path.
#include <stdint.h>
#include <stddef.h>
using IOReturn=int32_t; using IOOptionBits=uint32_t; using IODirection=uint32_t;
using IOPhysicalAddress=uint64_t; using IOByteCount=uint64_t; using IOVirtualAddress=uintptr_t;
constexpr IOReturn kIOReturnSuccess=0,kIOReturnBusy=-1,kIOReturnBadArgument=-2,kIOReturnNoResources=-3;
constexpr IODirection kIODirectionInOut=3;
constexpr IOOptionBits kIOMapUnique=0x10,kIOMapCacheMask=0xf00,kIOMapInhibitCache=0x100,kIOMapReadOnly=0x1000;
class IOMemoryMap {
public:
    IOVirtualAddress getVirtualAddress(); IOPhysicalAddress getPhysicalAddress();
    IOByteCount getLength(); IOOptionBits getMapOptions();
    IOPhysicalAddress getPhysicalSegment(IOByteCount,IOByteCount *,IOOptionBits=0);
    void release();
    void *memory=nullptr; uint64_t physical=0,bytes=0; unsigned ordinal=0;
};
class IOMemoryDescriptor {
public:
    static IOMemoryDescriptor *withPhysicalAddress(IOPhysicalAddress,IOByteCount,IODirection);
    IOMemoryMap *map(IOOptionBits); void release();
    uint64_t physical=0,bytes=0;unsigned ordinal=0;
};
