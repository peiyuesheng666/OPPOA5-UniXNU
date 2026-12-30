// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../../drivers/pbam00/iokit/Kernel/PbamSmem11Capture.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <memory>
#include <vector>
struct Io {
    static constexpr uint64_t primary=0x86300000,slot=0x1908000;
    uint8_t header[PbamSmem11::HeaderBytes]{};
    uint32_t owner=0,stealAt=0;
    unsigned reads=0,headerReads=0,unlocks=0,barriers=0;
    std::vector<uint64_t> addresses;
    Io() { put(64+7*4,0xb0000);put(192,1); }
    void put(size_t offset,uint32_t v) {
        for (unsigned i=0;i<4;++i) header[offset+i]=uint8_t(v>>(8*i));
    }
    uint32_t read32(uint64_t p) {
        ++reads;addresses.push_back(p);
        if (p==slot) return owner;
        assert(owner==1 && p>=primary && p-primary+4<=sizeof(header) && !(p&3));
        ++headerReads;const auto offset=static_cast<size_t>(p-primary);
        uint32_t value=0;for(unsigned i=0;i<4;++i)value|=uint32_t(header[offset+i])<<(8*i);
        if (stealAt && headerReads==stealAt) owner=2;
        return value;
    }
    void write32(uint64_t p,uint32_t value) {
        assert(p==slot);
        if (!value) {assert(owner==1);++unlocks;owner=0;}
        else {assert(value==1);if(!owner)owner=1;}
    }
    void barrier() { ++barriers; }
};
using C=PbamSmem11Capture<Io>;
using R=C::Result;
using H=PbamSmem11;
const PbamSfpbLock<Io>::Resource locks{0x1905000,0x8000,8};
struct Fixture {
    Io io;C capture{io};
    H::Region regions[2]{{Io::primary,0x100000},{0x60000,0x8000}};
    std::unique_ptr<C::Snapshot> snapshot{new C::Snapshot};
    Fixture() { assert(capture.bind(locks,regions,2)); }
};
int main() {
    { Io io;C c(io);std::unique_ptr<C::Snapshot> s(new C::Snapshot);
      assert(!s->view().data && c.tryCapture(*s)==R::Invalid && !io.reads);
      assert(c.lockResult()==PbamSfpbLock<Io>::Result::Invalid); }
    { Fixture f;assert(f.capture.tryCapture(*f.snapshot)==R::Ok);
      auto view=f.snapshot->view();assert(view.data && view.bytes==sizeof(f.io.header));
      assert(!memcmp(view.data,f.io.header,view.bytes));
      assert(f.io.headerReads==2100 && f.io.reads==2103 && f.io.unlocks==1 && !f.io.owner);
      for (size_t i=0;i<2100;++i)assert(f.io.addresses[i+2]==Io::primary+4*i);
      assert(f.capture.headerResult()==H::Result::Ok);
      f.io.header[100]^=0xff;assert(view.data[100]!=f.io.header[100]);
      assert(!f.capture.bind(locks,f.regions,2));
      // A later failed attempt cannot expose an older valid snapshot.
      f.io.owner=1;auto n=f.io.headerReads;
      assert(f.capture.tryCapture(*f.snapshot)==R::Busy && f.io.headerReads==n);
      assert(!f.snapshot->view().data && !f.snapshot->view().bytes && f.io.owner==1); }
    for (uint32_t owner:{1u,2u,UINT32_MAX}) {
      Fixture f;f.io.owner=owner;
      assert(f.capture.tryCapture(*f.snapshot)==R::Busy);
      assert(!f.io.headerReads && !f.io.unlocks && f.io.owner==owner);
      assert(!f.snapshot->view().data); }
    for (unsigned failure=0;failure<3;++failure) {
      Fixture f;
      if (failure==0)f.io.put(64+7*4,0xc0000);
      if (failure==1)f.io.put(192,0);
      if (failure==2)f.io.put(204,1);
      assert(f.capture.tryCapture(*f.snapshot)==R::InvalidHeader);
      assert(!f.snapshot->view().data && f.io.unlocks==1 && !f.io.owner);
      assert(f.capture.headerResult()==(failure?H::Result::Uninitialized:H::Result::Unsupported));
      f.io.put(64+7*4,0xb0000);f.io.put(192,1);f.io.put(204,0);
      assert(f.capture.tryCapture(*f.snapshot)==R::Ok && f.io.unlocks==2); }
    { Fixture f;f.io.stealAt=2100;
      assert(f.capture.tryCapture(*f.snapshot)==R::LostOwnership);
      assert(!f.snapshot->view().data && f.io.owner==2 && !f.io.unlocks);
      auto n=f.io.reads;assert(f.capture.tryCapture(*f.snapshot)==R::Faulted);
      assert(f.io.reads==n && f.io.owner==2); }
    // The bound resource copy cannot be redirected by later caller mutation.
    { Fixture f;f.regions[0].physical=0;
      assert(f.capture.tryCapture(*f.snapshot)==R::Ok); }
    for (unsigned invalid=0;invalid<6;++invalid) {
      Io io;C c(io);H::Region r[2]{{Io::primary,0x100000},{0x60000,0x8000}};
      if (invalid==0)r[0].bytes=H::HeaderBytes-1;
      if (invalid==1)r[1]=r[0];
      if (invalid==2)r[1].bytes=UINT64_MAX;
      if (invalid==3)r[0].physical=0;
      if (invalid==4)r[1]={0x1905000,0x8000};
      if (invalid==5)r[0]={0x1905000,0x8000};
      assert(!c.bind(locks,r,2) && !io.reads);
      r[0]={Io::primary,0x100000};r[1]={0x60000,0x8000};
      assert(c.bind(locks,r,2)); }
    { Io io;C c(io);H::Region r{Io::primary,0x100000};
      assert(!c.bind(locks,nullptr,1));assert(!c.bind(locks,&r,0));assert(!c.bind(locks,&r,5));
      assert(!c.bind({0,0x8000,8},&r,1));assert(!io.reads); }
    puts("PASS SMEM11 allocator-header capture: 2100 bounded protected word reads, owned snapshot, resource validation, busy and lost-owner invalidation, malformed-header unlock; fake I/O only, no channel tables/FIFO read");
}
