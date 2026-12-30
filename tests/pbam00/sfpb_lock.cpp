// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../../drivers/pbam00/iokit/Kernel/PbamSfpbLock.h"
#include <assert.h>
#include <stdio.h>
#include <string>
#include <type_traits>
#include <vector>
struct Event { char op; uint64_t slot; uint32_t value; };
struct Io {
    uint32_t owner=0;
    bool deny=false, releaseBeforeWrite=false;
    std::vector<Event> events;
    uint32_t read32(uint64_t slot) {
        events.push_back({'r',slot,owner}); return owner;
    }
    void write32(uint64_t slot,uint32_t value) {
        events.push_back({'w',slot,value});
        if (value==1 && releaseBeforeWrite) { owner=0;releaseBeforeWrite=false; }
        if (!value) { assert(owner==1); owner=0; }
        else { assert(value==1); if (!owner && !deny) owner=value; }
    }
    void barrier() { events.push_back({'b',0,0}); }
    std::string trace() const {
        std::string s;for (auto e:events)s+=e.op;return s;
    }
    void checkSlots(uint64_t expected) const {
        for (auto e:events) if (e.op!='b') assert(e.slot==expected);
    }
};
using L=PbamSfpbLock<Io>;
using R=L::Result;
static_assert(!std::is_copy_constructible<L>::value,"single owner");
static_assert(!std::is_move_constructible<L>::value,"stable owner");
static void invalid(L::Resource resource) {
    uint64_t output=0xabcdef;
    assert(!L::resolve(resource,output) && output==0xabcdef);
    Io io;L lock(io);assert(!lock.bind(resource));
    assert(lock.tryAcquire()==R::Invalid && lock.release()==R::Invalid);
    assert(!lock.held() && !lock.faulted() && !lock.physicalSlot());
    assert(io.events.empty());
}
int main() {
    const L::Resource target{0x1905000,0x8000,8};
    uint64_t slot=0;
    assert(L::resolve(target,slot) && slot==0x1908000);
    // Addresses/counts are resource inputs, not hardcoded MMIO locations.
    for (uint32_t count=4;count<33;++count) for (uint64_t stride:{4u,8u,4096u}) {
        Io io;L lock(io);L::Resource r{0x20000000,uint64_t(count)*stride,count};
        assert(lock.bind(r));assert(lock.physicalSlot()==r.physical+3*stride);
        assert(lock.release()==R::NotHeld && io.events.empty());
        assert(lock.tryAcquire()==R::Acquired && lock.held());
        assert(io.owner==1 && io.trace()=="rwbrb");
        auto n=io.events.size();assert(lock.tryAcquire()==R::AlreadyHeld);
        assert(!lock.bind(target) && io.events.size()==n);
        assert(lock.release()==R::Released && !lock.held() && !io.owner);
        assert(io.trace()=="rwbrbbrwb");
        n=io.events.size();assert(lock.release()==R::NotHeld && io.events.size()==n);
        io.checkSlots(r.physical+3*stride);
        assert(lock.tryAcquire()==R::Acquired && lock.release()==R::Released);
    }
    // Never adopt or release an APPS token that predates our attempt.
    { Io io;io.owner=1;L lock(io);assert(lock.bind(target));
      for (unsigned i=0;i<100;++i) assert(lock.tryAcquire()==R::BusyLocal);
      assert(io.events.size()==100 && io.trace()==std::string(100,'r'));
      assert(lock.release()==R::NotHeld && io.owner==1 && !lock.held()); }
    for (uint32_t owner:{2u,3u,8u,UINT32_MAX}) {
        Io io;io.owner=owner;L lock(io);assert(lock.bind(target));
        assert(lock.tryAcquire()==R::BusyRemote && io.owner==owner);
        assert(io.trace()=="rwbr" && !lock.held());
        assert(lock.release()==R::NotHeld && io.events.size()==4);
        io.owner=0;assert(lock.tryAcquire()==R::Acquired);
        assert(lock.release()==R::Released && !io.owner);
    }
    // A denied attempt is finite; it neither clears nor claims the lock.
    { Io io;io.deny=true;L lock(io);assert(lock.bind(target));
      for (unsigned i=0;i<1000;++i) assert(lock.tryAcquire()==R::BusyRemote);
      assert(io.events.size()==4000 && !io.owner && !lock.held()); }
    { Io io;io.owner=2;io.releaseBeforeWrite=true;L lock(io);assert(lock.bind(target));
      assert(lock.tryAcquire()==R::Acquired && lock.release()==R::Released); }
    // Lost ownership poisons this object. In particular it must not unlock
    // a remote CPU, retry, or make captured metadata eligible for use.
    for (uint32_t owner:{0u,2u,UINT32_MAX}) {
        Io io;L lock(io);assert(lock.bind(target));assert(lock.tryAcquire()==R::Acquired);
        io.events.clear();io.owner=owner;
        assert(lock.release()==R::LostOwnership && io.trace()=="br");
        assert(io.owner==owner && !lock.held() && lock.faulted());
        auto n=io.events.size();assert(lock.tryAcquire()==R::Faulted);
        assert(lock.release()==R::Faulted && !lock.bind(target) && io.events.size()==n);
    }
    invalid({0,0x8000,8});invalid({0x1001,0x8000,8});invalid({0x1000,0,8});
    invalid({0x1000,0x8000,0});invalid({0x1000,0x8000,3});
    invalid({0x1000,0x8001,8});invalid({0x1000,24,4});invalid({0x1000,8,8});
    invalid({UINT64_MAX-3,8,4});invalid({0x1000,UINT64_MAX,8});
    // Last representable aligned region and wide address arithmetic.
    assert(L::resolve({UINT64_MAX-31,28,7},slot));assert(slot==UINT64_MAX-19);
    assert(L::resolve({0x1000,0xfffffffcu,0x3fffffffu},slot) && slot==0x100c);
    puts("PASS SFPB lock: 87 resource geometries, inherited/local/remote ownership, bounded denial, barrier ordering, lost-owner refusal and no forced unlock; fake I/O only");
}
