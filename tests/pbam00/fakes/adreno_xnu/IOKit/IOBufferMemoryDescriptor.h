// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// Host-only fault-injection fixture. Never include this directory in XNU builds.
#include <stddef.h>
#include <stdint.h>
using IOReturn = int32_t;
using IOOptionBits = uint32_t;
using IOByteCount = uint64_t;
using addr64_t = uint64_t;
using IOVirtualAddress = uintptr_t;
using task_t = void *;
extern task_t kernel_task;
constexpr IOReturn kIOReturnSuccess = 0, kIOReturnBusy = -1;
constexpr IOReturn kIOReturnBadArgument = -2, kIOReturnNoMemory = -3;
constexpr IOReturn kIOReturnNoResources = -4, kIOReturnNotReady = -5;
constexpr IOOptionBits kIODirectionInOut = 3;
constexpr IOOptionBits kIOMemoryPhysicallyContiguous = 0x10;
constexpr IOOptionBits kIOMemoryMapperNone = 0x20;
class IOBufferMemoryDescriptor {
public:
    static IOBufferMemoryDescriptor *inTaskWithPhysicalMask(
        task_t, IOOptionBits, uint64_t, uint64_t);
    IOReturn prepare(IOOptionBits);
    IOReturn complete(IOOptionBits);
    addr64_t getPhysicalSegment(uint64_t, IOByteCount *, IOOptionBits);
    void *getBytesNoCopy();
    void release();
    void *storage = nullptr;
    size_t bytes = 0;
    uint64_t physical = 0;
    unsigned ordinal = 0;
    bool prepared = false;
};
