// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../../drivers/pbam00/iokit/Kernel/PbamSmem11Xnu.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <memory>
#include <string>
extern "C" { unsigned long gPhysBase=0xa0100000, real_phys_size=0x10000000; }
size_t smemTestPageMask=4095;
namespace {
bool irq=true;
unsigned calls=0, descriptors=0, maps=0, failure=0, barriers=0, unlocks=0;
unsigned lastOwner=0;
bool reservedAllowed=false;
unsigned reservedCalls=0;
uint32_t *lockWord=nullptr;
uint8_t *header=nullptr;
IOSimpleLock *activeGate=nullptr;
void put(uint8_t *p,size_t off,uint32_t v) { memcpy(p+off,&v,4); }
void reset(unsigned fail=0) {
 assert(!maps&&!descriptors);
 reservedAllowed=false;reservedCalls=0;
 failure=fail;calls=barriers=unlocks=0;lastOwner=0;lockWord=nullptr;header=nullptr;
 irq=true;activeGate=nullptr;gPhysBase=0xa0100000;real_phys_size=0x10000000;
}
}
extern "C" int pbam_smem_reserved_pages(uint64_t physical,uint64_t bytes) {
 assert(irq&&!activeGate);++reservedCalls;
 return reservedAllowed&&physical>=0x86300000&&bytes<=0x86400000-physical;
}
bool ml_set_interrupts_enabled(bool value) { bool before=irq;irq=value;return before; }
bool IOSimpleLockTryLock(IOSimpleLock *gate) {
 assert(!irq);if(gate->held)return false;
 gate->held=true;activeGate=gate;return true;
}
void IOSimpleLockUnlockEnableInterrupt(IOSimpleLock *gate,IOInterruptState state) {
 assert(!irq&&gate->held&&activeGate==gate);
 gate->held=false;activeGate=nullptr;irq=state;++unlocks;
}
void OSSynchronizeIO() { assert(!irq&&activeGate&&activeGate->held);++barriers; }
IOMemoryDescriptor *IOMemoryDescriptor::withPhysicalAddress(
 IOPhysicalAddress physical,IOByteCount bytes,IODirection direction) {
 assert(irq&&!activeGate);const unsigned ordinal=++calls;
 assert(ordinal<=2&&!(physical&smemTestPageMask)&&!(bytes&smemTestPageMask));
 if(failure==(ordinal-1)*7+1)return nullptr;
 auto *d=new IOMemoryDescriptor;d->physical=physical;d->bytes=bytes;
 d->direction=direction;d->ordinal=ordinal;++descriptors;return d;
}
IOMemoryMap *IOMemoryDescriptor::map(IOOptionBits options) {
 assert(irq&&!activeGate);
 assert(options==(kIOMapInhibitCache|(ordinal==1?kIOMapReadOnly:0)));
 assert(direction==(ordinal==1?kIODirectionIn:kIODirectionInOut));
 if(failure==(ordinal-1)*7+2)return nullptr;
 auto *m=new IOMemoryMap;m->physical=physical;m->bytes=bytes;m->ordinal=ordinal;
 assert(!posix_memalign(&m->memory,smemTestPageMask+1,size_t(bytes)));
 memset(m->memory,0,size_t(bytes));++maps;
 if(ordinal==1) {header=static_cast<uint8_t *>(m->memory);put(header,64+7*4,0xb0000);put(header,192,1);}
 else lockWord=reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(m->memory)+0x1908000-physical);
 return m;
}
void IOMemoryDescriptor::release() {assert(irq&&!activeGate);--descriptors;delete this;}
IOVirtualAddress IOMemoryMap::getVirtualAddress() {
 unsigned mode=failure-(ordinal-1)*7;
 if(mode==3)return 0;
 if(mode==4)return reinterpret_cast<uintptr_t>(memory)+1;
 if(mode==7)return UINTPTR_MAX-3;
 return reinterpret_cast<uintptr_t>(memory);
}
IOPhysicalAddress IOMemoryMap::getPhysicalAddress() {
 return failure==(ordinal-1)*7+5?physical+4:physical;
}
IOByteCount IOMemoryMap::getLength() {return failure==(ordinal-1)*7+6?bytes-1:bytes;}
void IOMemoryMap::release() {
 assert(irq&&!activeGate);
 if(ordinal==2) { lastOwner=*lockWord;lockWord=nullptr; }
 else header=nullptr;
 free(memory);--maps;delete this;
}
using X=PbamSmem11Xnu;
using R=X::Result;
const X::LockResource locks{0x1905000,0x8000,8};
const X::Region regions[2]{{0x86300000,0x100000},{0x60000,0x8000}};
int main() {
 unsigned scenarios=0;
 for(auto mask:{4095u,16383u}) {
  smemTestPageMask=mask;
  // Real v380 envelope covers SMEM, but only a core-proven full-page
  // reservation may override that coarse overlap. Denials perform no I/O.
  for(bool granted:{false,true}) {
   reset();reservedAllowed=granted;gPhysBase=0x20204000;real_phys_size=0xde000000;
   IOSimpleLock gate;X x(gate);
   const auto result=x.create(locks,regions,2);
   assert(result==(granted?kIOReturnSuccess:kIOReturnNoResources));
   assert(reservedCalls==1);
   assert(granted ? calls==2&&maps==2 : !calls&&!maps&&!descriptors);
   assert(!barriers);x.destroy();++scenarios;
  }
  // A reservation cannot grant an SFPB/RAM alias, or unrelated header range.
  {reset();reservedAllowed=true;gPhysBase=0x1908000;real_phys_size=0xf0000000;
   IOSimpleLock gate;X x(gate);
   assert(x.create(locks,regions,2)==kIOReturnNoResources&&!calls&&!reservedCalls);
   assert(x.createDiagnostic().stage==X::CreateStage::LockRamAlias);++scenarios;}
  {reset();reservedAllowed=true;gPhysBase=0x20204000;real_phys_size=0xde000000;
   X::Region other[2]{{0x86500000,0x100000},regions[1]};IOSimpleLock gate;X x(gate);
   assert(x.create(locks,other,2)==kIOReturnNoResources&&!calls&&!reservedCalls);
   assert(x.createDiagnostic().stage==X::CreateStage::HeaderRamAlias);++scenarios;}
  for(unsigned fail=1;fail<=14;++fail) {
   reset(fail);IOSimpleLock gate;X x(gate);
   assert(x.createStageName()==std::string("not_attempted"));
   assert(x.create(locks,regions,2)==kIOReturnNoResources);
   const auto expected = fail == 1 ? X::CreateStage::HeaderDescriptor :
       fail == 2 ? X::CreateStage::HeaderMap : fail <= 7 ? X::CreateStage::HeaderGeometry :
       fail == 8 ? X::CreateStage::LockDescriptor : fail == 9 ? X::CreateStage::LockMap :
       X::CreateStage::LockGeometry;
   const auto diagnostic=x.createDiagnostic();
   assert(diagnostic.stage==expected);
   assert(diagnostic.headerPages.physical==regions[0].physical);
   assert(diagnostic.headerPages.bytes==(mask==4095 ? 12288u : 16384u));
   assert(diagnostic.lockPage.physical==(0x1908000u & ~mask));
   assert(diagnostic.lockPage.bytes==mask+1u);
   assert(diagnostic.ram.physical==gPhysBase&&diagnostic.ram.bytes==real_phys_size);
   assert(!maps&&!descriptors&&!barriers);
   auto count=calls;assert(x.create(locks,regions,2)==kIOReturnBusy&&calls==count);
   assert(x.createDiagnostic().stage==expected);
   x.destroy();assert(x.createDiagnostic().stage==expected);
   ++scenarios;
  }
  {reset();IOSimpleLock gate;X x(gate);std::unique_ptr<X::Snapshot> out(new X::Snapshot);
   assert(x.tryCapture(*out)==R::NotReady&&!out->view().data);
   assert(x.create(locks,regions,2)==kIOReturnSuccess&&maps==2&&descriptors==2);
   assert(x.createDiagnostic().stage==X::CreateStage::Ready);
   assert(std::string(x.createStageName())=="ready");
   assert(!*lockWord&&x.tryCapture(*out)==R::Ok&&out->view().bytes==8400);
   assert(!*lockWord&&irq&&!gate.held&&barriers==4&&unlocks==1);
   // Busy local acquisition neither blocks nor exposes an old successful view.
   gate.held=true;auto n=barriers;
   assert(x.tryCapture(*out)==R::LocalBusy&&!out->view().data&&barriers==n&&gate.held&&irq);
   gate.held=false;
   // Inherited APPS ownership is never released or reset, including teardown.
   *lockWord=1;assert(x.tryCapture(*out)==R::RemoteBusy&&!out->view().data);
   assert(*lockWord==1&&barriers==n&&irq&&!gate.held);
   x.destroy();assert(lastOwner==1&&!maps&&!descriptors);
   assert(x.tryCapture(*out)==R::NotReady&&!out->view().data);++scenarios;}
  {reset();IOSimpleLock gate;X x(gate);std::unique_ptr<X::Snapshot> out(new X::Snapshot);
   assert(x.create(locks,regions,2)==kIOReturnSuccess);
   put(header,192,0);assert(x.tryCapture(*out)==R::InvalidHeader);
   assert(!out->view().data&&!*lockWord&&irq&&!gate.held);
   put(header,192,1);irq=false;
   assert(x.tryCapture(*out)==R::Ok&&!irq&&!gate.held);
   irq=true;x.destroy();++scenarios;}
  for(unsigned invalid=0;invalid<8;++invalid) {
   reset();IOSimpleLock gate;X x(gate);X::Region rs[2]{regions[0],regions[1]};
   X::LockResource ls=locks;
   if(invalid==0)rs[0].bytes=8400;
   if(invalid==1)ls.bytes=4;
   if(invalid==2)gPhysBase=0;
   if(invalid==3)real_phys_size=0;
   if(invalid==4)gPhysBase=UINT64_MAX-3;
   if(invalid==5)gPhysBase=0x86300000;
   if(invalid==6)gPhysBase=0x1908000;
   if(invalid==7)rs[1]=rs[0];
   assert(x.create(ls,rs,2)!=kIOReturnSuccess&&!calls&&!maps&&!descriptors);
   const auto expected=invalid==0 ? X::CreateStage::InvalidPages :
       invalid==1 ? X::CreateStage::InvalidResources : invalid<=4 ? X::CreateStage::InvalidRam : invalid==5 ? X::CreateStage::HeaderRamAlias :
       invalid==6 ? X::CreateStage::LockRamAlias : X::CreateStage::InvalidResources;
   if(x.createDiagnostic().stage!=expected)
       fprintf(stderr,"invalid case=%u page_mask=%zu stage=%s expected=%u\n",
               invalid,smemTestPageMask,x.createStageName(),static_cast<unsigned>(expected));
   assert(x.createDiagnostic().stage==expected);
   assert(!barriers);++scenarios;
  }
  // A RAM overlap in page padding still rejects the map before any I/O.
  for(bool headerAlias:{false,true}) {
   reset();IOSimpleLock gate;X x(gate);
   gPhysBase=headerAlias ? regions[0].physical+PbamSmem11::HeaderBytes : 0x1908004;
   real_phys_size=4;
   assert(x.create(locks,regions,2)==kIOReturnNoResources&&!calls&&!barriers);
   assert(x.createDiagnostic().stage==(headerAlias ? X::CreateStage::HeaderRamAlias :
                                                   X::CreateStage::LockRamAlias));
   assert(std::string(x.createStageName())==(headerAlias ? "header_ram_alias" : "lock_ram_alias"));
   ++scenarios;
  }
 }
 assert(!maps&&!descriptors);
 printf("PASS SMEM11 concrete XNU mapping: %u cases with 4/16KiB pages, RAM alias rejection, RO header/RW lock, allocation/map stage diagnostics and cleanup, retained failure and page-padding alias rejection, inherited lock retention, IRQ restoration and nonblocking local contention; fake IOKit, not hardware arbitration\n",scenarios);
}
