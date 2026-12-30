// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <mach/vm_param.h>
#include <libkern/OSAtomic.h>
#include "PbamAdrenoFirmware.h"
#include "PbamAdrenoPageTables.h"

// Only for small bootstrap allocations; render targets need a scatter/gather
// allocator. Must run on a sleepable, single-owner thread. The owner must stop
// GPU DMA and retire any SMMU context BEFORE releasing/destroying these buffers.
class PbamAdrenoDmaBuffer {
public:
    static constexpr size_t MaxBytes = 1024u * 1024u;
    PbamAdrenoDmaBuffer() = default;
    ~PbamAdrenoDmaBuffer() { release(); }
    PbamAdrenoDmaBuffer(const PbamAdrenoDmaBuffer &) = delete;
    PbamAdrenoDmaBuffer &operator=(const PbamAdrenoDmaBuffer &) = delete;

    IOReturn create(size_t bytes, unsigned physicalBits) {
        if (descriptor_) return kIOReturnBusy;
        if (!bytes || bytes > MaxBytes ||
            (physicalBits != 32u && physicalBits != 36u && physicalBits != 40u))
            return kIOReturnBadArgument;
        const size_t rounded = (bytes + PAGE_MASK) & ~size_t(PAGE_MASK);
        const uint64_t limit = UINT64_C(1) << physicalBits;
        descriptor_ = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
            kernel_task, kIODirectionInOut | kIOMemoryPhysicallyContiguous |
            kIOMemoryMapperNone, rounded, limit - 1u);
        if (!descriptor_) return kIOReturnNoMemory;
        const IOReturn error = descriptor_->prepare(kIODirectionInOut);
        if (error != kIOReturnSuccess) { release(); return error; }
        prepared_ = true;
        IOByteCount segmentBytes = 0;
        const addr64_t physical = descriptor_->getPhysicalSegment(
            0, &segmentBytes, kIOMemoryMapperNone);
        void *memory = descriptor_->getBytesNoCopy();
        if (!memory || !physical || segmentBytes < rounded ||
            (physical & 4095u) || (reinterpret_cast<uintptr_t>(memory) & 4095u) ||
            physical >= limit || rounded > limit - physical) {
            release();
            return kIOReturnNoResources;
        }
        memory_ = memory;
        physical_ = physical;
        capacity_ = rounded;
        bzero(memory_, capacity_);
        return kIOReturnSuccess;
    }
    void release() {
        if (descriptor_) {
            if (prepared_) descriptor_->complete(kIODirectionInOut);
            descriptor_->release();
        }
        descriptor_ = nullptr;
        prepared_ = false;
        memory_ = nullptr;
        physical_ = 0;
        capacity_ = 0;
    }
    IOReturn cleanCPUWrites() const {
        if (!prepared_) return kIOReturnNotReady;
        return IOFlushProcessorCache(kernel_task,
            reinterpret_cast<IOVirtualAddress>(memory_), capacity_);
    }
    void *cpu() const { return memory_; }
    uint64_t physical() const { return physical_; }
    size_t capacity() const { return capacity_; }
private:
    IOBufferMemoryDescriptor *descriptor_ = nullptr;
    void *memory_ = nullptr;
    uint64_t physical_ = 0;
    size_t capacity_ = 0;
    bool prepared_ = false;
};

// Real XNU memory allocation + ordinary microcode staging, not a GPU start.
// Fixed, separated IOVA windows leave guard space after each bootstrap buffer.
// Does not load/authenticate a506_zap, enable clocks/power, select/route an SMMU
// context, write TTBR/TCR/TCR2/MAIR, invalidate TLBs or submit GPU commands.
// Once allocation is attempted, failure is terminal and releases its memory;
// no stale physical/GPU address is exported. Never copy an instance.
class PbamAdrenoBootstrapMemory {
public:
    static constexpr uint64_t Pm4Iova = 0x10000000u;
    static constexpr uint64_t PfpIova = 0x10200000u;
    static constexpr uint64_t RingIova = 0x10400000u;
    static constexpr uint64_t ResultIova = 0x10600000u;
    static constexpr size_t RingBytes = 32768u;
    PbamAdrenoBootstrapMemory() = default;
    PbamAdrenoBootstrapMemory(const PbamAdrenoBootstrapMemory &) = delete;
    PbamAdrenoBootstrapMemory &operator=(const PbamAdrenoBootstrapMemory &) = delete;

    IOReturn stage(const void *pm4, size_t pm4Bytes,
                   const void *pfp, size_t pfpBytes, unsigned physicalBits) {
        if (attempted_) return kIOReturnBusy;
        PbamAdrenoFirmware pm4File, pfpFile;
        if (pm4File.parse(pm4, pm4Bytes) != PbamAdrenoFirmware::Result::Ok ||
            pfpFile.parse(pfp, pfpBytes) != PbamAdrenoFirmware::Result::Ok ||
            pm4File.payloadBytes > PbamAdrenoDmaBuffer::MaxBytes ||
            pfpFile.payloadBytes > PbamAdrenoDmaBuffer::MaxBytes)
            return kIOReturnBadArgument;
        attempted_ = true;
        PbamAdrenoDmaBuffer *buffers[] = { &tableMemory_, &pm4_, &pfp_, &ring_, &result_ };
        const size_t sizes[] = { 65536u, pm4File.payloadBytes, pfpFile.payloadBytes,
                                 RingBytes, PbamAdrenoPageTables::PageBytes };
        for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
            const IOReturn error = buffers[i]->create(sizes[i], physicalBits);
            if (error != kIOReturnSuccess) return fail(error);
        }
        if (!pm4File.copyPayload(pm4_.cpu(), pm4_.capacity()) ||
            !pfpFile.copyPayload(pfp_.cpu(), pfp_.capacity()))
            return fail(kIOReturnBadArgument);
        using MappingResult = PbamAdrenoPageTables::Result;
        if (tables_.init(tableMemory_.cpu(), tableMemory_.capacity(),
                         tableMemory_.physical(), physicalBits) != MappingResult::Ok ||
            tables_.map(Pm4Iova, pm4_.physical(), pm4_.capacity(), false) != MappingResult::Ok ||
            tables_.map(PfpIova, pfp_.physical(), pfp_.capacity(), false) != MappingResult::Ok ||
            tables_.map(RingIova, ring_.physical(), ring_.capacity(), true) != MappingResult::Ok ||
            tables_.map(ResultIova, result_.physical(), result_.capacity(), true) != MappingResult::Ok)
            return fail(kIOReturnNoResources);
        for (const auto *buffer : buffers) {
            const IOReturn error = buffer->cleanCPUWrites();
            if (error != kIOReturnSuccess) return fail(error);
        }
        OSSynchronizeIO();
        tables_.seal();
        pm4Words_ = static_cast<uint32_t>(pm4File.payloadBytes / 4u);
        pfpWords_ = static_cast<uint32_t>(pfpFile.payloadBytes / 4u);
        pm4Version_ = pm4File.version;
        pfpVersion_ = pfpFile.version;
        staged_ = true;
        return kIOReturnSuccess;
    }
    bool staged() const { return staged_; }
    uint64_t rootPhysical() const { return staged_ ? tables_.rootPhysical() : 0; }
    uint64_t translationControl() const { return staged_ ? tables_.translationControl() : 0; }
    uint32_t pm4Words() const { return staged_ ? pm4Words_ : 0; }
    uint32_t pfpWords() const { return staged_ ? pfpWords_ : 0; }
    uint32_t pm4Version() const { return staged_ ? pm4Version_ : 0; }
    uint32_t pfpVersion() const { return staged_ ? pfpVersion_ : 0; }
    void *ringCpu() const { return staged_ ? ring_.cpu() : nullptr; }
    void *resultCpu() const { return staged_ ? result_.cpu() : nullptr; }
private:
    PbamAdrenoDmaBuffer tableMemory_, pm4_, pfp_, ring_, result_;
    PbamAdrenoPageTables tables_;
    uint32_t pm4Words_ = 0, pfpWords_ = 0, pm4Version_ = 0, pfpVersion_ = 0;
    bool attempted_ = false, staged_ = false;
    IOReturn fail(IOReturn error) {
        tableMemory_.release(); pm4_.release(); pfp_.release();
        ring_.release(); result_.release();
        return error;
    }
};
