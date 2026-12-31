// SPDX-License-Identifier: BSD-2-Clause-Patent
// Production discovery with fault-injected IOKit and synthetic shared metadata.
#include "../../drivers/pbam00/iokit/Kernel/PbamSmem11Xnu.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
extern "C" { unsigned long gPhysBase=0xa0100000, real_phys_size=0x10000000; }
size_t smemTestPageMask=4095;
namespace {
using X=PbamSmem11Xnu;
using D=X::DiscoveryResult;
uint8_t *bank=nullptr, *lockBank=nullptr;
uint32_t *lockWord=nullptr;
bool irq=true;
IOSimpleLock *active=nullptr;
unsigned calls=0, descriptors=0, maps=0, outsideBarriers=0;
unsigned failOrdinal=0, failMode=0, mutate=0;
bool wordFlags=false,reservedAllowed=false;
unsigned reservedCalls=0,denyReservedCall=0;
void put(uint8_t *p,size_t off,uint32_t v) { std::memcpy(p+off,&v,4); }
void item(unsigned id,unsigned offset,unsigned bytes,unsigned base=0) {
 auto *p=bank+208+16*id;put(p,0,1);put(p,4,offset);put(p,8,bytes);put(p,12,base);
}
void entry(unsigned table,unsigned slot,unsigned cid=4) {
 auto *p=bank+(table?0x4800:0x4000)+32*slot;
 std::memcpy(p,"rpm_requests",13);put(p,20,cid);put(p,24,15|512);put(p,28,1);
}
void reset(bool words=false) {
 assert(!maps&&!descriptors);
 if(!bank) { assert(!posix_memalign(reinterpret_cast<void **>(&bank),16384,0x100000));
             assert(!posix_memalign(reinterpret_cast<void **>(&lockBank),16384,0x8000)); }
 std::memset(bank,0,0x100000);std::memset(lockBank,0,0x8000);
 lockWord=reinterpret_cast<uint32_t *>(lockBank+0x3000);
 reservedAllowed=false;reservedCalls=denyReservedCall=0;
 calls=outsideBarriers=failOrdinal=failMode=mutate=0;irq=true;active=nullptr;
 wordFlags=words;gPhysBase=0xa0100000;real_phys_size=0x10000000;
 put(bank,64+7*4,0xb0000);put(bank,192,1);
 item(13,0x4000,2048);item(266,0x4800,2048);
 item(18,0x6000,words?88:40);item(342,0x1000,2048,0x60002);
 entry(0,6);
 const size_t half=words?44:20;
 put(bank+0x6000,0,2);put(bank+0x6000,half,1);
 put(bank+0x6000,words?36:12,4);put(bank+0x6000,words?40:16,8);
}
bool empty(const X::Discovery &v) {
 return !v.channel.tableItem&&!v.channel.info.physical&&!v.channel.fifo.physical&&
        !v.channel.cid&&!v.tx.state&&!v.rx.state&&!v.tx.head&&!v.rx.head;
}
}
extern "C" int pbam_smem_reserved_pages(uint64_t physical,uint64_t bytes) {
 assert(irq&&!active);++reservedCalls;
 return reservedAllowed&&reservedCalls!=denyReservedCall&&
        physical>=0x86300000&&bytes<=0x86400000-physical;
}
bool ml_set_interrupts_enabled(bool v) {bool old=irq;irq=v;return old;}
bool IOSimpleLockTryLock(IOSimpleLock *g) {
 assert(!irq);if(g->held)return false;g->held=true;active=g;return true;
}
void IOSimpleLockUnlockEnableInterrupt(IOSimpleLock *g,IOInterruptState state) {
 assert(!irq&&g==active&&g->held);g->held=false;active=nullptr;irq=state;
}
void OSSynchronizeIO() {
 if(!irq) {assert(active&&active->held);return;}
 assert(!active);++outsideBarriers;
 if(mutate==1&&outsideBarriers==7) put(bank+0x6000,wordFlags?40:16,12);
 if(mutate==2&&outsideBarriers==9) put(bank+0x4000,6*32+20,5);
 if(outsideBarriers==12) {
  if(mutate==3)item(18,0x7000,wordFlags?88:40);
  if(mutate==4)item(13,0x8000,2048);
  if(mutate==5)put(bank,208+16*266,0);
  if(mutate==6)put(bank,192,0);
  if(mutate==7)*lockWord=1;
 }
}
IOMemoryDescriptor *IOMemoryDescriptor::withPhysicalAddress(
 IOPhysicalAddress physical,IOByteCount bytes,IODirection direction) {
 assert(irq&&!active&&!(physical&smemTestPageMask)&&!(bytes&smemTestPageMask));
 ++calls;
 // Fail if any FIFO/AUX, notification, or unrelated MMIO mapping is attempted.
 assert((physical>=0x86300000&&physical+bytes<=0x86400000)||
        (physical>=0x1905000&&physical+bytes<=0x190d000));
 assert(direction==(calls==2?kIODirectionInOut:kIODirectionIn));
 if(calls==failOrdinal&&failMode==1)return nullptr;
 auto *p=new IOMemoryDescriptor;p->physical=physical;p->bytes=bytes;
 p->direction=direction;p->ordinal=calls;++descriptors;return p;
}
IOMemoryMap *IOMemoryDescriptor::map(IOOptionBits options) {
 assert(irq&&!active);
 assert(options==(kIOMapInhibitCache|(ordinal==2?0:kIOMapReadOnly)));
 if(ordinal==failOrdinal&&failMode==2)return nullptr;
 auto *p=new IOMemoryMap;p->physical=physical;p->bytes=bytes;p->ordinal=ordinal;
 p->memory=physical>=0x86300000?bank+physical-0x86300000:lockBank+physical-0x1905000;
 ++maps;return p;
}
void IOMemoryDescriptor::release() {assert(irq&&!active);--descriptors;delete this;}
IOVirtualAddress IOMemoryMap::getVirtualAddress() {
 if(ordinal==failOrdinal) {
  if(failMode==3)return 0;
  if(failMode==4)return reinterpret_cast<uintptr_t>(memory)+1;
  if(failMode==7)return UINTPTR_MAX-3;
 }
 return reinterpret_cast<uintptr_t>(memory);
}
IOPhysicalAddress IOMemoryMap::getPhysicalAddress() {
 return physical+(ordinal==failOrdinal&&failMode==5?4:0);
}
IOByteCount IOMemoryMap::getLength() {return bytes-(ordinal==failOrdinal&&failMode==6?1:0);}
void IOMemoryMap::release() {assert(irq&&!active);--maps;delete this;}
int main() {
 unsigned scenarios=0;
 const X::Region regions[]={{0x86300000,0x100000},{0x60000,0x8000}};
 for(auto mask:{4095u,16383u}) {
  smemTestPageMask=mask;
  for(bool denied:{false,true}) {
   reset();reservedAllowed=true;gPhysBase=0x20204000;real_phys_size=0xde000000;
   IOSimpleLock gate;X x(gate);
   std::unique_ptr<X::DiscoveryScratch> scratch(new X::DiscoveryScratch);
   X::Discovery out;
   assert(x.create({0x1905000,0x8000,8},regions,2)==kIOReturnSuccess&&reservedCalls==1);
   if(denied)denyReservedCall=2;
   const auto rc=x.discoverRpm(*scratch,out);
   assert(rc==(denied?D::MappingFailed:D::Ok));
   assert(denied ? empty(out)&&calls==2 : out.channel.cid==4&&calls==5);
   assert(reservedCalls==(denied?2u:4u));
   if(denied) {
    const auto count=calls,checks=reservedCalls;
    assert(x.discoverRpm(*scratch,out)==D::MappingFailed&&empty(out));
    assert(calls==count&&reservedCalls==checks);
   }
   x.destroy();++scenarios;
  }
  for(bool words:{false,true}) {
   reset(words);IOSimpleLock gate;X x(gate);
   std::unique_ptr<X::DiscoveryScratch> scratch(new X::DiscoveryScratch);
   X::Discovery out;
   assert(x.discoverRpm(*scratch,out)==D::NotReady&&empty(out));
   assert(x.create({0x1905000,0x8000,8},regions,2)==kIOReturnSuccess);
   assert(x.discoverRpm(*scratch,out)==D::Ok);
   assert(out.channel.tableItem==13&&out.channel.slot==6&&out.channel.cid==4);
   assert(out.channel.infoItem==18&&out.channel.fifoItem==342);
   assert(out.channel.wordFlags==words&&out.channel.fifoBytesPerDirection==1024);
   assert(out.tx.state==2&&out.rx.state==1&&out.tx.tail==4&&out.tx.head==8);
   assert(calls==5&&maps==2&&descriptors==2&&!*lockWord&&outsideBarriers==12);
   // A formerly successful output must disappear on local contention.
   gate.held=true;assert(x.discoverRpm(*scratch,out)==D::CaptureFailed&&empty(out));
   gate.held=false;x.destroy();assert(!maps&&!descriptors);++scenarios;
  }
  for(unsigned mutation=1;mutation<=7;++mutation) {
   reset();IOSimpleLock gate;X x(gate);
   std::unique_ptr<X::DiscoveryScratch> scratch(new X::DiscoveryScratch);
   X::Discovery out;
   assert(x.create({0x1905000,0x8000,8},regions,2)==kIOReturnSuccess);
   assert(x.discoverRpm(*scratch,out)==D::Ok);outsideBarriers=0;mutate=mutation;
   const auto rc=x.discoverRpm(*scratch,out);
   assert(rc==(mutation>=6?D::CaptureFailed:D::Changing));
   assert(empty(out)&&maps==2&&descriptors==2&&irq&&!gate.held);
   if(mutation==7)assert(*lockWord==1);
   x.destroy();assert(!maps&&!descriptors);++scenarios;
  }
  for(unsigned ordinal=3;ordinal<=5;++ordinal)for(unsigned mode=1;mode<=7;++mode) {
   reset();failOrdinal=ordinal;failMode=mode;IOSimpleLock gate;X x(gate);
   std::unique_ptr<X::DiscoveryScratch> scratch(new X::DiscoveryScratch);
   X::Discovery out;
   assert(x.create({0x1905000,0x8000,8},regions,2)==kIOReturnSuccess);
   assert(x.discoverRpm(*scratch,out)==D::MappingFailed&&empty(out));
   assert(maps==2&&descriptors==2&&irq&&!gate.held&&!*lockWord);
   auto before=calls;
   assert(x.discoverRpm(*scratch,out)==D::MappingFailed&&empty(out)&&calls==before);
   x.destroy();assert(!maps&&!descriptors);++scenarios;
  }
  for(unsigned invalid=0;invalid<16;++invalid) {
   reset(invalid==9);IOSimpleLock gate;X x(gate);
   std::unique_ptr<X::DiscoveryScratch> scratch(new X::DiscoveryScratch);
   X::Discovery out;D expected=D::InvalidChannel;
   if(invalid==0) {put(bank,208+16*13,0);put(bank,208+16*266,0);expected=D::NotFound;}
   if(invalid==1) {item(13,0x4000,2040);expected=D::InvalidAllocation;}
   if(invalid==2) {item(266,0x4000,2048);expected=D::InvalidAllocation;}
   if(invalid==3)entry(1,7);
   if(invalid==4)item(18,0x6000,48);
   if(invalid==5)item(18,0x4000,40);
   if(invalid==6) {put(bank+0x6000,0,7);expected=D::InvalidInfo;}
   if(invalid==7) {bank[0x6004]=2;expected=D::InvalidInfo;}
   if(invalid==8) {put(bank+0x6000,12,1024);expected=D::InvalidInfo;}
   if(invalid==9) {put(bank+0x6000,40,3);expected=D::InvalidInfo;}
   if(invalid==10)put(bank+0x4000,6*32+20,64);
   if(invalid==11) {put(bank+0x4000,6*32+24,14|512);expected=D::NotFound;}
   if(invalid==12) {put(bank,192,0);expected=D::CaptureFailed;}
   if(invalid==13) {put(bank,208+16*342+12,0x70000);}
   if(invalid==14) {item(342,0x1000,3072,0x60002);}
   if(invalid==15) {put(bank+0x4000,6*32+28,0);expected=D::NotFound;}
   assert(x.create({0x1905000,0x8000,8},regions,2)==kIOReturnSuccess);
   auto rc=x.discoverRpm(*scratch,out);
   if(rc!=expected)std::fprintf(stderr,"invalid=%u got=%u expected=%u\n",invalid,unsigned(rc),unsigned(expected));
   assert(rc==expected&&empty(out)&&maps==2&&descriptors==2&&!*lockWord&&irq);
   x.destroy();assert(!maps&&!descriptors);++scenarios;
  }
  // The second table uses different item bases; no hard-coded 18/342 owner.
  {reset();IOSimpleLock gate;X x(gate);
   std::unique_ptr<X::DiscoveryScratch> scratch(new X::DiscoveryScratch);X::Discovery out;
   std::memset(bank+0x4000,0,2048);entry(1,11,7);
   item(145,0x6000,40);item(209,0x1000,2048,0x60002);
   assert(x.create({0x1905000,0x8000,8},regions,2)==kIOReturnSuccess);
   assert(x.discoverRpm(*scratch,out)==D::Ok&&out.channel.tableItem==266);
   assert(out.channel.cid==7&&out.channel.infoItem==145&&out.channel.fifoItem==209);
   x.destroy();++scenarios;}
 }
 assert(!maps&&!descriptors);std::free(bank);std::free(lockBank);
 std::printf("PASS %u production XNU SMD discovery cases: both layouts/tables, 4/16KiB mappings, changing metadata, stale-output clearing, malformed geometry, 42 map faults, inherited lock preservation, no FIFO/notification maps; synthetic metadata only\n",scenarios);
}
