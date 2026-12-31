// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <mach/vm_param.h>
#include "PbamSmemResources.h"
#include "PbamSmdMappedIo.h"

extern "C" unsigned long gPhysBase, real_phys_size;
extern "C" int pbam_smem_reserved_pages(uint64_t start, uint64_t length);
extern "C" int pbam_apcs_shared_mapping(vm_offset_t *address, vm_size_t *bytes);

// Explicit, sleepable owner only. NOT connected to gpu smem/smd or v380.
// Caller must quiesce its packet owner before destroy; the authority outlives
// this factory and all its clients. Maps/objects do not establish ownership.
class PbamSmdMappedXnu {
public:
    using Region = PbamSmem11::Region;
    using Channel = PbamSmem11::Channel;
    using Config = PbamSmemResources::RpmConfig;
    class Authority : public PbamSmdMappedIo::Authority {
    public:
        // Obtain an independently verified, exclusively owned containing MMIO
        // aperture from the notification/IRQ owner. The 4-byte DT word does NOT
        // authorize its page padding. Never invent an aperture by rounding it.
        virtual bool notificationAperture(const Config &, Region &out) const = 0;
        // Must validate current allocations, exclude incompatible existing CPU
        // aliases, own the edge/IRQ and grant ONE persistent mapping permit.
        // A repeated object/address (ABA) is not a replacement owner. false has
        // no side effects. A permit is never released/reissued by this factory,
        // including faults/destruction. It is separate from a reconciled channel
        // claim; no channel claim or device access is made during creation.
        virtual bool approveMappings(const void *factory, const Config &,
                                     const Channel &, const Region *pages,
                                     size_t count) = 0;
        virtual bool mappingPermitHeld(const void *factory) const = 0;
    };
    enum class Stage { NotAttempted, Resources, ChannelGeometry, Pages,
                       NotificationAperture, Ram, RamAlias, Authority,
                       Descriptor, Mapping, Geometry, Cache, VirtualAlias,
                       Adapter, Ready, NotificationMapping };
    explicit PbamSmdMappedXnu(Authority &authority)
        : authority_(authority), bridge_(*this) {}
    ~PbamSmdMappedXnu() { destroy(); }
    PbamSmdMappedXnu(const PbamSmdMappedXnu &) = delete;
    PbamSmdMappedXnu &operator=(const PbamSmdMappedXnu &) = delete;
    Stage stage() const { return stage_; }
    size_t failedMap() const { return failedMap_; }
    size_t mapCount() const { return mapCount_; }

    // Re-read the explicit opt-in ADT resource contract, rather than accepting
    // a caller-populated config as proof. Channel metadata must be validated
    // again by the real authority, not just a repeatable diagnostic snapshot.
    template <typename Reader> IOReturn create(Reader &dt, const Channel &channel) {
        if (attempted_) return kIOReturnBusy;
        attempted_ = true;
        Config config;
        if (!PbamSmemResources::loadRpm(dt, config))
            return fail(Stage::Resources, kIOReturnBadArgument);
        if (!validChannel(config, channel))
            return fail(Stage::ChannelGeometry, kIOReturnBadArgument);
        Region info{}, fifo{}, notification{}, aperture{};
        if (!pages(channel.info.physical, channel.info.bytes, info) ||
            !pages(channel.fifo.physical, channel.fifo.bytes, fifo) ||
            !pages(config.notifyPhysical, 4u, notification) ||
            !contains(config.smem.regions[channel.info.region], info) ||
            !contains(config.smem.regions[channel.fifo.region], fifo))
            return fail(Stage::Pages, kIOReturnBadArgument);
        if (!authority_.notificationAperture(config, aperture) || !valid(aperture) ||
            !contains(aperture, notification) ||
            overlaps(aperture, config.smem.regions[0]) ||
            overlaps(aperture, config.smem.regions[1]))
            return fail(Stage::NotificationAperture, kIOReturnNoResources);
        const Region ram{gPhysBase, real_phys_size};
        if (!valid(ram)) return fail(Stage::Ram, kIOReturnBadArgument);
        // The coarse XNU RAM envelope includes the primary SMEM reservation.
        // Use the same full-page core proof as metadata maps, never a channel
        // snapshot/permit as RAM proof. Auxiliary and notification RAM deny.
        if (!ramSafe(info, ram) || !ramSafe(fifo, ram) || overlaps(notification, ram))
            return fail(Stage::RamAlias, kIOReturnNoResources);
        // CPU clocks already use this permanent io_map page. Never create a
        // second IOKit notification alias or round an absent mapping into a
        // new grant. This query does not map, notify or establish edge ownership.
        uintptr_t notificationAddress = 0;
        if (!sharedNotification(notification, notificationAddress))
            return fail(Stage::NotificationMapping, kIOReturnNoResources);
        // Coalesce shared/adjacent pages within one resource, avoiding two
        // aliases for disjoint allocations that occupy the same CPU page.
        const bool join = channel.info.region == channel.fifo.region &&
            (overlaps(info, fifo) || info.physical + info.bytes == fifo.physical ||
             fifo.physical + fifo.bytes == info.physical);
        slots_[0].pages = info;
        if (join) {
            const uint64_t start = info.physical < fifo.physical ? info.physical : fifo.physical;
            const uint64_t end = info.physical + info.bytes > fifo.physical + fifo.bytes ?
                info.physical + info.bytes : fifo.physical + fifo.bytes;
            slots_[0].pages = {start, end - start};
        } else slots_[1].pages = fifo;
        const size_t fifoSlot = join ? 0u : 1u;
        const size_t notificationSlot = join ? 1u : 2u;
        slots_[notificationSlot].pages = notification;
        slots_[notificationSlot].address = notificationAddress;
        notificationSlot_ = notificationSlot;
        mapCount_ = notificationSlot + 1u;
        Region requested[3]{};
        for (size_t i = 0; i < mapCount_; ++i) requested[i] = slots_[i].pages;
        if (!authority_.approveMappings(this, config, channel, requested, mapCount_) ||
            !authority_.mappingPermitHeld(this))
            return fail(Stage::Authority, kIOReturnNoResources);
        for (size_t i = 0; i < mapCount_; ++i) {
            failedMap_ = i;
            if (!authority_.mappingPermitHeld(this)) return fail(Stage::Authority, kIOReturnNoResources);
            if (!notificationLive())
                return fail(Stage::NotificationMapping, kIOReturnNoResources);
            Slot &slot = slots_[i];
            if (i == notificationSlot_) {
                // Borrowed permanent core mapping: never release/unmap it.
                for (size_t j = 0; j < i; ++j)
                    if (overlaps({slot.address, slot.pages.bytes},
                                 {slots_[j].address, slots_[j].pages.bytes}))
                        return fail(Stage::VirtualAlias, kIOReturnNoResources);
                continue;
            }
            // Approval/earlier maps must not let a stale reservation proof
            // authorize the next CPU-page span (including a coalesced span).
            if (!ramSafe(slot.pages, ram))
                return fail(Stage::RamAlias, kIOReturnNoResources);
            slot.descriptor = IOMemoryDescriptor::withPhysicalAddress(
                slot.pages.physical, slot.pages.bytes, kIODirectionInOut);
            if (!slot.descriptor) return fail(Stage::Descriptor, kIOReturnNoResources);
            slot.map = slot.descriptor->map(kIOMapInhibitCache | kIOMapUnique);
            if (!slot.map) return fail(Stage::Mapping, kIOReturnNoResources);
            slot.address = slot.map->getVirtualAddress();
            IOByteCount contiguous = 0;
            if (!slot.address || (slot.address & PAGE_MASK) ||
                slot.map->getPhysicalAddress() != slot.pages.physical ||
                slot.map->getLength() != slot.pages.bytes ||
                slot.pages.bytes > UINTPTR_MAX - slot.address ||
                slot.map->getPhysicalSegment(0u, &contiguous) != slot.pages.physical ||
                contiguous < slot.pages.bytes)
                return fail(Stage::Geometry, kIOReturnNoResources);
            const IOOptionBits options = slot.map->getMapOptions();
            if (!(options & kIOMapUnique) || (options & kIOMapCacheMask) != kIOMapInhibitCache || (options & kIOMapReadOnly))
                return fail(Stage::Cache, kIOReturnNoResources);
            for (size_t j = 0; j < i; ++j)
                if (overlaps({slot.address, slot.pages.bytes},
                             {slots_[j].address, slots_[j].pages.bytes}))
                    return fail(Stage::VirtualAlias, kIOReturnNoResources);
        }
        if (!authority_.mappingPermitHeld(this)) return fail(Stage::Authority, kIOReturnNoResources);
        if (!notificationLive()) return fail(Stage::NotificationMapping, kIOReturnNoResources);
        adapter_ = new PbamSmdMappedIo(bridge_, view(0u, channel.info), view(fifoSlot, channel.fifo),
            {reinterpret_cast<volatile void *>(slots_[notificationSlot].address +
                (config.notifyPhysical - notification.physical)), 4u},
            channel.fifoBytesPerDirection, channel.wordFlags);
        if (!adapter_ || !adapter_->valid()) return fail(Stage::Adapter, kIOReturnNoResources);
        ready_ = true; stage_ = Stage::Ready;
        return kIOReturnSuccess;
    }
    PbamSmdMappedIo *io() {
        return ready_ && authority_.mappingPermitHeld(this) && notificationLive() ? adapter_ : nullptr;
    }
    // Retire CPU mappings only, never remote indices/state, notify word, inherited
    // lock, channel lease or mapping permit. A second create remains rejected.
    void destroy() {
        ready_ = false;
        delete adapter_; adapter_ = nullptr;
        for (size_t i = 3u; i > 0u; --i) {
            Slot &slot = slots_[i - 1u];
            if (slot.map) slot.map->release();
            if (slot.descriptor) slot.descriptor->release();
            slot.map = nullptr; slot.descriptor = nullptr; slot.address = 0;
        }
    }
private:
    // Every old adapter pointer also checks the factory's current mapping permit
    // before access; revocation cannot be bypassed by caching io().
    class Bridge final : public PbamSmdMappedIo::Authority {
    public:
        explicit Bridge(PbamSmdMappedXnu &owner) : owner_(owner) {}
        bool tryEnter() override { return live() && owner_.authority_.tryEnter(); }
        void leave() override { owner_.authority_.leave(); }
        bool claimReconciled(const void *io) override {
            return live() && owner_.authority_.claimReconciled(io);
        }
        bool owns(const void *io) const override { return live() && owner_.authority_.owns(io); }
        void acquire() override { owner_.authority_.acquire(); }
        void release() override { owner_.authority_.release(); }
    private:
        bool live() const { return owner_.ready_ && owner_.authority_.mappingPermitHeld(&owner_) && owner_.notificationLive(); }
        PbamSmdMappedXnu &owner_;
    };
    struct Slot { Region pages{}; IOMemoryDescriptor *descriptor = nullptr;
                  IOMemoryMap *map = nullptr; uintptr_t address = 0; };
    IOReturn fail(Stage stage, IOReturn result) { stage_ = stage; destroy(); return result; }
    PbamSmdMappedIo::View view(size_t slot, const PbamSmem11::Span &span) const {
        return {reinterpret_cast<volatile void *>(slots_[slot].address +
                    (span.physical - slots_[slot].pages.physical)), span.bytes};
    }
    static bool sharedNotification(Region pages, uintptr_t &out) {
        out = 0;
        // The actual core broker proves only this permanent 4 KiB Device view.
        // No invented 16 KiB padding or fallback descriptor is accepted.
        if (PAGE_MASK != 0xfffu || pages.physical != 0x0b011000u ||
            pages.bytes != 0x1000u) return false;
        vm_offset_t address = 0;
        vm_size_t bytes = 0;
        if (!pbam_apcs_shared_mapping(&address, &bytes) || !address ||
            (address & PAGE_MASK) || bytes != pages.bytes ||
            bytes > UINTPTR_MAX - address) return false;
        out = address;
        return true;
    }
    bool notificationLive() const {
        if (!mapCount_ || notificationSlot_ >= mapCount_) return false;
        uintptr_t address = 0;
        return sharedNotification(slots_[notificationSlot_].pages, address) &&
               address == slots_[notificationSlot_].address;
    }
    static bool ramSafe(Region page, Region ram) {
        if (!overlaps(page, ram)) return true;
        // No proof call outside the board's primary reservation; a true answer
        // is only local no-VM/no-linear-alias evidence, NOT remote ownership.
        return page.physical >= 0x86300000u && page.physical < 0x86400000u &&
               page.bytes <= 0x86400000u - page.physical &&
               pbam_smem_reserved_pages(page.physical, page.bytes);
    }
    static bool valid(Region r) { return r.physical && r.bytes && r.bytes <= UINT64_MAX - r.physical; }
    static bool contains(Region outer, Region inner) {
        return inner.physical >= outer.physical && inner.bytes <= outer.bytes &&
               inner.physical - outer.physical <= outer.bytes - inner.bytes;
    }
    static bool overlaps(Region a, Region b) {
        return a.physical < b.physical + b.bytes && b.physical < a.physical + a.bytes;
    }
    static bool pages(uint64_t start, uint64_t bytes, Region &out) {
        const uint64_t mask = PAGE_MASK;
        if (!mask || (mask & (mask + 1u)) || !start || !bytes || bytes > UINT64_MAX - start ||
            start + bytes > UINT64_MAX - mask) return false;
        const uint64_t base = start & ~mask;
        out = {base, ((start + bytes + mask) & ~mask) - base};
        return valid(out);
    }
    static bool validSpan(const Config &config, const PbamSmem11::Span &span) {
        if (span.region >= 2u || !span.bytes || (span.offset & 7u) || (span.bytes & 7u)) return false;
        const Region resource = config.smem.regions[span.region];
        return span.offset <= resource.bytes && span.bytes <= resource.bytes - span.offset &&
            span.physical == resource.physical + span.offset &&
            (span.region != 0u || span.offset >= PbamSmem11::HeaderBytes);
    }
    static bool validChannel(const Config &config, const Channel &c) {
        const bool first = c.tableItem == 13u;
        return (first || c.tableItem == 266u) && c.cid < 64u && c.slot < 64u &&
            c.infoItem == (first ? 14u : 138u) + c.cid &&
            c.fifoItem == (first ? 338u : 202u) + c.cid &&
            validSpan(config, c.info) && validSpan(config, c.fifo) &&
            c.info.bytes == (c.wordFlags ? 88u : 40u) &&
            c.fifoBytesPerDirection >= 32u &&
            !(c.fifoBytesPerDirection & (c.fifoBytesPerDirection - 1u)) &&
            uint64_t(c.fifo.bytes) == 2u * uint64_t(c.fifoBytesPerDirection) &&
            !overlaps({c.info.physical, c.info.bytes}, {c.fifo.physical, c.fifo.bytes});
    }
    Authority &authority_;
    Bridge bridge_;
    Slot slots_[3]{};
    PbamSmdMappedIo *adapter_ = nullptr;
    Stage stage_ = Stage::NotAttempted;
    size_t failedMap_ = 0, mapCount_ = 0, notificationSlot_ = 0;
    bool attempted_ = false, ready_ = false;
};
