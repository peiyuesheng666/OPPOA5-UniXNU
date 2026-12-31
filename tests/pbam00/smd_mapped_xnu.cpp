// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../../drivers/pbam00/iokit/Kernel/PbamSmdMappedXnu.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <new>
#include <string>
#include <vector>
extern "C" { unsigned long gPhysBase=0xa0100000,real_phys_size=0x10000000; }
size_t smdMappingPageMask=4095;
// Synthetic core proof. The real carveout implementation is exercised
// separately by test_smem_carveout_gate.py; none of this establishes phone RAM.
static bool reservedActive=false,forceReservedAnswer=false;
static unsigned reservedCalls=0,reservedFailAt=0;
extern "C" int pbam_smem_reserved_pages(uint64_t physical,uint64_t bytes) {
    ++reservedCalls;
    if(reservedFailAt && reservedCalls>=reservedFailAt)return 0;
    if(forceReservedAnswer)return 1; // Out-of-primary callers must NEVER ask.
    return reservedActive && bytes && !((physical|bytes)&smdMappingPageMask) &&
        physical>=0x86300000 && physical<0x86400000 &&
        bytes<=0x86400000-physical && physical>=gPhysBase &&
        physical-gPhysBase<real_phys_size &&
        bytes<=real_phys_size-(physical-gPhysBase);
}

// Simulated permanent core broker mapping. Only host memory, not a phone VA.
alignas(4096) static uint8_t notificationPage[4096];
static bool notificationReady=true;
static unsigned notificationQueries=0,notificationFailAt=0,notificationMode=0;
extern "C" int pbam_apcs_shared_mapping(vm_offset_t *address,vm_size_t *bytes) {
    ++notificationQueries;
    *address=0;*bytes=0;
    if(!notificationReady || (notificationFailAt&&notificationQueries>=notificationFailAt))return 0;
    *address=reinterpret_cast<uintptr_t>(notificationPage);*bytes=4096;
    if(notificationMode==1)*address=0;
    if(notificationMode==2)*address+=4;
    if(notificationMode==3)*bytes=16384;
    if(notificationMode==4)*address=UINTPTR_MAX&~uintptr_t(4095);
    if(notificationMode==5)*address+=4096;
    return 1;
}

using X=PbamSmdMappedXnu;
using S=X::Stage;
using C=X::Channel;
using Key=std::pair<std::string,std::string>;
struct Reader {
    std::map<Key,std::vector<uint8_t>> props;
    bool get(const char *path,const char *name,const void *&p,size_t &bytes) {
        auto i=props.find({path,name});if(i==props.end())return false;
        p=i->second.data();bytes=i->second.size();return true;
    }
    void text(const char *p,const char *k,const char *v) {
        props[{p,k}]={v,v+strlen(v)+1};
    }
    void number(const char *p,const char *k,uint64_t v,size_t n=4) {
        auto &b=props[{p,k}];b.clear();for(size_t i=0;i<n;++i)b.push_back(uint8_t(v>>(8*i)));
    }
    void pair(const char *p,const char *k,uint64_t a,uint64_t n) {
        number(p,k,a,8);auto &b=props[{p,k}];for(unsigned i=0;i<8;++i)b.push_back(uint8_t(n>>(8*i)));
    }
    Reader() {
        text("/","compatible","qcom,sdm450");text("/chosen","darwin-board","pbam00");
        const char *r="/pbam00-resources",*s="/pbam00-resources/smem",*l="/pbam00-resources/sfpb",*m="/pbam00-resources/smd-rpm";
        text(r,"compatible","pbam00,smem-metadata-v1");number(r,"soc-id",338);
        text(s,"compatible","qcom,smem");pair(s,"primary",0x86300000,0x100000);pair(s,"auxiliary",0x60000,0x8000);
        text(l,"compatible","qcom,ipc-spinlock-sfpb");pair(l,"resource",0x1905000,0x8000);
        number(l,"qcom,num-locks",8);number(l,"smem-lock-index",3);
        text(m,"compatible","pbam00,smd-rpm-v1");text(m,"channel-name","rpm_requests");number(m,"edge",15);
        pair(m,"notify-register",0xb011008,4);number(m,"notify-mask",1);number(m,"gic-intid",200);
    }
};
struct Authority final : X::Authority {
    const void *factory=nullptr,*owner=nullptr;
    bool permit=false,approve=true,keep=true,apertureOk=true,gate=false,claim=true,issued=false;
    unsigned approvals=0,enters=0,claims=0,barriers=0;
    X::Region aperture{0xb010000,0x4000};
    std::vector<X::Region> pages;
    bool notificationAperture(const X::Config &c,X::Region &out) const override {
        assert(c.notifyPhysical==0xb011008&&c.notifyMask==1&&c.interrupt==200);
        out=aperture;return apertureOk;
    }
    bool approveMappings(const void *f,const X::Config &,const C &,const X::Region *rs,size_t n) override {
        ++approvals;if(factory||!approve)return false;
        factory=f;pages.assign(rs,rs+n);permit=keep;return true;
    }
    bool mappingPermitHeld(const void *f) const override {return permit&&factory==f;}
    bool tryEnter() override {++enters;if(gate)return false;gate=true;return true;}
    void leave() override {assert(gate);gate=false;}
    bool claimReconciled(const void *p) override {
        ++claims;assert(gate);if(!claim||issued)return false;owner=p;issued=true;return true;
    }
    bool owns(const void *p) const override {return gate&&issued&&owner==p;}
    void acquire() override {assert(gate);++barriers;}
    void release() override {assert(gate);++barriers;}
};
namespace {
unsigned ordinal=0,descriptors=0,maps=0,target=0,mode=0,scenarios=0;
bool unchanged=true;
std::vector<IOMemoryMap *> live;
Authority *active=nullptr;
bool inject(unsigned n,unsigned m) {return target==n&&mode==m;}
void reset(unsigned t=0,unsigned m=0) {
    assert(!descriptors&&!maps&&live.empty());ordinal=0;target=t;mode=m;unchanged=true;
    gPhysBase=0xa0100000;real_phys_size=0x10000000;active=nullptr;
    reservedActive=forceReservedAnswer=false;reservedCalls=reservedFailAt=0;
    notificationReady=true;notificationQueries=notificationFailAt=notificationMode=0;
    memset(notificationPage,0x5a,sizeof(notificationPage));
}
C channel(bool shared=false,bool word=false) {
    C c{};c.tableItem=13;c.slot=21;c.cid=7;c.infoItem=21;c.fifoItem=345;
    c.info={0x86304000,0x4000,word?88u:40u,0};
    c.fifo={shared?0x86304100u:0x86306000u,shared?0x4100u:0x6000u,1024,0};
    c.fifoBytesPerDirection=512;c.wordFlags=word;return c;
}
uint8_t *physical(uint64_t p) {
    if(p>=0xb011000&&p<0xb012000)return notificationPage+(p-0xb011000);
    for(auto *m:live)if(p>=m->physical&&p-m->physical<m->bytes)
        return static_cast<uint8_t *>(m->memory)+p-m->physical;
    assert(false);return nullptr;
}
}
IOMemoryDescriptor *IOMemoryDescriptor::withPhysicalAddress(IOPhysicalAddress p,IOByteCount n,IODirection d) {
    assert(active&&active->permit&&!active->gate&&d==kIODirectionInOut);
    assert(!(p&smdMappingPageMask)&&!(n&smdMappingPageMask));
    const unsigned id=++::ordinal;if(inject(id,1))return nullptr;
    auto *out=new IOMemoryDescriptor;out->physical=p;out->bytes=n;out->ordinal=id;++descriptors;return out;
}
IOMemoryMap *IOMemoryDescriptor::map(IOOptionBits options) {
    assert(options==(kIOMapInhibitCache|kIOMapUnique)&&active->permit&&!active->gate);
    if(inject(ordinal,2))return nullptr;
    auto *out=new IOMemoryMap;out->physical=physical;out->bytes=bytes;out->ordinal=ordinal;
    assert(!posix_memalign(&out->memory,smdMappingPageMask+1,size_t(bytes)));
    memset(out->memory,0x5a,size_t(bytes));live.push_back(out);++maps;
    if(inject(ordinal,14))active->permit=false;
    return out;
}
void IOMemoryDescriptor::release(){assert(!active->gate);--descriptors;delete this;}
IOVirtualAddress IOMemoryMap::getVirtualAddress() {
    if(inject(ordinal,3))return 0;
    if(inject(ordinal,4))return reinterpret_cast<uintptr_t>(memory)+4;
    if(inject(ordinal,8))return UINTPTR_MAX&~uintptr_t(smdMappingPageMask);
    if(inject(ordinal,13))return reinterpret_cast<uintptr_t>(live.front()->memory);
    return reinterpret_cast<uintptr_t>(memory);
}
IOPhysicalAddress IOMemoryMap::getPhysicalAddress(){return physical+(inject(ordinal,5)?4u:0u);}
IOByteCount IOMemoryMap::getLength(){return bytes-(inject(ordinal,6)?1u:0u);}
IOOptionBits IOMemoryMap::getMapOptions() {
    if(inject(ordinal,11))return kIOMapUnique;
    if(inject(ordinal,15))return kIOMapInhibitCache;
    return kIOMapUnique|kIOMapInhibitCache|(inject(ordinal,12)?kIOMapReadOnly:0);
}
IOPhysicalAddress IOMemoryMap::getPhysicalSegment(IOByteCount off,IOByteCount *n,IOOptionBits opts) {
    assert(!off&&!opts);*n=bytes-(inject(ordinal,10)?1u:0u);return physical+(inject(ordinal,9)?4u:0u);
}
void IOMemoryMap::release() {
    assert(!active->gate&&live.back()==this);
    if(unchanged)for(size_t i=0;i<bytes;++i)assert(static_cast<uint8_t *>(memory)[i]==0x5a);
    free(memory);live.pop_back();--maps;delete this;
}
int main() {
    for(auto mask:{4095u}) {
        smdMappingPageMask=mask;
        for(bool shared:{false,true})for(bool word:{false,true}) {
            reset();Authority a;active=&a;Reader dt;X x(a);auto c=channel(shared,word);
            assert(x.stage()==S::NotAttempted&&x.io()==nullptr);
            assert(x.create(dt,c)==kIOReturnSuccess&&x.stage()==S::Ready);
            assert(x.mapCount()==(shared||mask==16383?2u:3u));
            assert(maps==x.mapCount()-1&&descriptors==maps&&a.approvals==1&&!a.claims&&!a.enters);
            auto *io=x.io();assert(io&&io->valid());
            assert(!io->write(PbamSmdMappedIo::Direction::Tx,PbamSmdMappedIo::Field::State,0));
            assert(x.create(dt,c)==kIOReturnBusy&&a.approvals==1);
            x.destroy();assert(!maps&&!descriptors&&x.io()==nullptr&&x.stage()==S::Ready);
            assert(a.permit&&a.factory==&x&&!a.owner&&!a.claims);
            assert(x.create(dt,c)==kIOReturnBusy);++scenarios;
        }
        // The actual v380/v381 coarse RAM envelope contains the SMEM
        // carveout. Only a positive full-CPU-page core proof can admit it.
        for(bool shared:{false,true})for(bool word:{false,true}) {
            reset();Authority a;active=&a;Reader dt;X x(a);
            gPhysBase=0x20204000;real_phys_size=0xde000000;reservedActive=true;
            assert(x.create(dt,channel(shared,word))==kIOReturnSuccess);
            assert(x.stage()==S::Ready && a.approvals==1 && reservedCalls>=3);
            assert(!a.claims&&!a.enters);
            x.destroy();assert(!maps&&!descriptors);++scenarios;
        }
        {reset();Authority a;active=&a;Reader dt;X x(a);
         gPhysBase=0x20204000;real_phys_size=0xde000000;
         assert(x.create(dt,channel())==kIOReturnNoResources);
         assert(x.stage()==S::RamAlias && reservedCalls==1 && !ordinal&&!a.approvals);
         ++scenarios;}
        // Recheck after approval and before each primary map: no stale proof.
        const unsigned primaryMaps=mask==4095?2u:1u;
        for(unsigned fail=3;fail<=2u+primaryMaps;fail++) {
            reset();Authority a;active=&a;Reader dt;X x(a);
            gPhysBase=0x20204000;real_phys_size=0xde000000;
            reservedActive=true;reservedFailAt=fail;
            assert(x.create(dt,channel())==kIOReturnNoResources);
            assert(x.stage()==S::RamAlias && reservedCalls==fail && a.approvals==1);
            assert(!maps&&!descriptors&&!a.claims&&!a.enters);
            assert(x.create(dt,channel())==kIOReturnBusy);++scenarios;
        }
        // Even a lying proof provider cannot authorize other resource pages.
        for(unsigned kind=0;kind<2;kind++) {
            reset();Authority a;active=&a;Reader dt;X x(a);auto c=channel();
            forceReservedAnswer=true;
            if(kind==0) {
                c.tableItem=266;c.infoItem=145;c.fifoItem=209;
                c.info.region=c.fifo.region=1;
                c.info.offset=0;c.info.physical=0x60000;
                c.fifo.offset=0x1000;c.fifo.physical=0x61000;
                gPhysBase=0x60000;real_phys_size=0x8000;
            } else {gPhysBase=0xb010000;real_phys_size=0x4000;}
            assert(x.create(dt,c)==kIOReturnNoResources);
            assert(x.stage()==S::RamAlias && !reservedCalls && !ordinal&&!a.approvals);
            ++scenarios;
        }
        // A full CPU page, not just the logical item, must fit the proof.
        for(unsigned edge=0;edge<2;edge++) {
            reset();Authority a;active=&a;Reader dt;X x(a);auto c=channel();
            reservedActive=true;
            const uint64_t page=c.info.physical&~uint64_t(mask);
            gPhysBase=page+(edge?0u:4u);real_phys_size=mask+(edge?0u:1u);
            assert(x.create(dt,c)==kIOReturnNoResources);
            assert(x.stage()==S::RamAlias && reservedCalls==1 && !ordinal&&!a.approvals);
            ++scenarios;
        }
        const unsigned count=mask==4095?2u:1u;
        for(unsigned t=1;t<=count;++t)for(unsigned m:{1u,2u,3u,4u,5u,6u,8u,9u,10u,11u,12u,13u,14u,15u}) {
            if(m==13&&t==1)continue;
            reset(t,m);Authority a;active=&a;Reader dt;X x(a);
            assert(x.create(dt,channel())==kIOReturnNoResources&&!x.io());
            const S expected=m==1?S::Descriptor:m==2?S::Mapping:m==11||m==12||m==15?S::Cache:m==13?S::VirtualAlias:m==14?S::Authority:S::Geometry;
            assert(x.stage()==expected&&!maps&&!descriptors&&!a.claims&&!a.enters);
            assert(x.create(dt,channel())==kIOReturnBusy);
            x.destroy();assert(x.stage()==expected);++scenarios;
        }
        for(unsigned bad=0;bad<16;++bad) {
            reset();Authority a;active=&a;Reader dt;X x(a);auto c=channel();
            if(bad==0)c.tableItem=99;
            if(bad==1)c.slot=64;
            if(bad==2)c.cid=64;
            if(bad==3)c.infoItem++;
            if(bad==4)c.fifoItem++;
            if(bad==5)c.info.region=2;
            if(bad==6)c.info.physical+=8;
            if(bad==7)c.info.offset=0;
            if(bad==8)c.info.bytes=48;
            if(bad==9)c.fifoBytesPerDirection=31;
            if(bad==10)c.fifoBytesPerDirection=511;
            if(bad==11)c.fifo.bytes-=8;
            if(bad==12)c.wordFlags=true;
            if(bad==13)c.fifo.physical=c.info.physical,c.fifo.offset=c.info.offset;
            if(bad==14)c.fifo.offset=0xfffffff8,c.fifo.physical=0x86300000ull+c.fifo.offset;
            if(bad==15)c.info.offset=0x1000,c.info.physical=0x86301000;
            assert(x.create(dt,c)==kIOReturnBadArgument&&x.stage()==S::ChannelGeometry&&!ordinal&&!a.approvals);++scenarios;
        }
        for(unsigned bad=0;bad<8;++bad) {
            reset();Authority a;active=&a;Reader dt;X x(a);
            if(bad==0)a.apertureOk=false;
            if(bad==1)a.aperture={0xb011008,4};
            if(bad==2)a.aperture={UINT64_MAX-3,8};
            if(bad==3)a.aperture={0,0};
            if(bad==4)gPhysBase=0;
            if(bad==5)real_phys_size=0;
            if(bad==6)gPhysBase=UINT64_MAX-3,real_phys_size=8;
            if(bad==7)gPhysBase=channel().info.physical+channel().info.bytes,real_phys_size=4;
            assert(x.create(dt,channel())!=kIOReturnSuccess&&!ordinal&&!a.approvals);
            assert(x.stage()==(bad<4?S::NotificationAperture:bad<7?S::Ram:S::RamAlias));++scenarios;
        }
        for(bool approve:{false,true}) {
            reset();Authority a;active=&a;a.approve=approve;a.keep=false;Reader dt;X x(a);
            assert(x.create(dt,channel())==kIOReturnNoResources&&x.stage()==S::Authority&&!ordinal&&a.approvals==1);++scenarios;
        }
        {reset();Authority a;active=&a;Reader dt;
         alignas(X) unsigned char storage[sizeof(X)];
         auto *first=new(storage) X(a);assert(first->create(dt,channel())==kIOReturnSuccess);
         first->~X();auto before=ordinal;
         auto *second=new(storage) X(a);
         assert(second->create(dt,channel())==kIOReturnNoResources&&second->stage()==S::Authority);
         assert(ordinal==before&&a.approvals==2&&!maps&&!descriptors);
         second->~X();++scenarios;}
        for(auto physicalRam:{uint64_t(0x86306400),uint64_t(0xb01100c)}) {
         reset();Authority a;active=&a;Reader dt;X x(a);gPhysBase=physicalRam;real_phys_size=4;
         assert(x.create(dt,channel())==kIOReturnNoResources&&x.stage()==S::RamAlias&&!ordinal&&!a.approvals);++scenarios;
        }
        {reset();Authority a;active=&a;Reader dt;X x(a);auto c=channel(true,true);
         assert(x.create(dt,c)==kIOReturnSuccess);auto *io=x.io();unchanged=false;
         assert(io->tryEnter()&&io->claimReconciled());
         assert(io->write(PbamSmdMappedIo::Direction::Tx,PbamSmdMappedIo::Field::State,0));
         assert(*reinterpret_cast<uint32_t *>(physical(c.info.physical))==0);
         assert(io->notify());assert(*reinterpret_cast<uint32_t *>(physical(0xb011008))==1);
         for(unsigned i=0;i<8;++i)assert(physical(0xb011000)[i]==0x5a);
         assert(physical(0xb01100c)[0]==0x5a);
         a.permit=false;assert(!x.io()&&!io->notify()&&!io->write(PbamSmdMappedIo::Direction::Tx,PbamSmdMappedIo::Field::State,1));
         io->leave();auto enters=a.enters;assert(!io->tryEnter()&&a.enters==enters);
         x.destroy();assert(!maps&&!descriptors&&a.issued&&a.owner==io&&a.claims==1);++scenarios;}
        {reset();Authority a;active=&a;Reader dt;dt.props.erase({"/pbam00-resources/smd-rpm","compatible"});X x(a);
         assert(x.create(dt,channel())==kIOReturnBadArgument&&x.stage()==S::Resources&&!ordinal&&!a.approvals);++scenarios;}
        {reset();Authority a;active=&a;Reader dt;X x(a);auto c=channel();
         c.tableItem=266;c.infoItem=145;c.fifoItem=209;
         c.info.region=1;c.info.offset=0;c.info.physical=0x60000;
         c.fifo.region=1;c.fifo.offset=0x1000;c.fifo.physical=0x61000;
         assert(x.create(dt,c)==kIOReturnSuccess);x.destroy();++scenarios;}
    }
    // A 16 KiB notification footprint cannot borrow the core's 4 KiB page.
    smdMappingPageMask=16383;
    {reset();Authority a;active=&a;Reader dt;X x(a);
     assert(x.create(dt,channel())==kIOReturnNoResources&&x.stage()==S::NotificationMapping);
     assert(!ordinal&&!a.approvals&&!notificationQueries);++scenarios;}
    smdMappingPageMask=4095;
    for(unsigned bad=0;bad<5;++bad) {
     reset();Authority a;active=&a;Reader dt;X x(a);
     notificationReady=bad!=0;notificationMode=bad;
     assert(x.create(dt,channel())==kIOReturnNoResources&&x.stage()==S::NotificationMapping);
     assert(!ordinal&&!a.approvals&&!maps&&!descriptors);++scenarios;
    }
    for(unsigned fail=2;fail<=5;++fail) {
     reset();Authority a;active=&a;Reader dt;X x(a);notificationFailAt=fail;
     assert(x.create(dt,channel())==kIOReturnNoResources&&x.stage()==S::NotificationMapping);
     assert(!maps&&!descriptors&&!a.claims&&!a.enters);
     assert(x.create(dt,channel())==kIOReturnBusy);++scenarios;
    }
    {reset();Authority a;active=&a;Reader dt;X x(a);
     assert(x.create(dt,channel())==kIOReturnSuccess);
     assert(ordinal==2&&maps==2&&x.mapCount()==3);
     auto *io=x.io();assert(io);
     assert(io->tryEnter()&&io->claimReconciled());
     notificationReady=false;assert(!x.io()&&!io->notify());
     io->leave();assert(!io->tryEnter());
     x.destroy();assert(!maps&&!descriptors&&a.issued);
     for(auto b:notificationPage){assert(b==0x5a);}
     ++scenarios;}
    {reset();Authority a;active=&a;Reader dt;X x(a);
     assert(x.create(dt,channel())==kIOReturnSuccess);
     auto *io=x.io();assert(io);
     notificationMode=5;assert(!x.io()&&!io->tryEnter());
     notificationMode=0;x.destroy();++scenarios;}
    // Valid logical auxiliary spans do not authorize page padding outside it.
    smdMappingPageMask=65535;reset();Authority a;active=&a;Reader dt;X x(a);auto c=channel();
    c.info.region=1;c.info.offset=0;c.info.physical=0x60000;
    assert(x.create(dt,c)==kIOReturnBadArgument&&x.stage()==S::Pages&&!ordinal&&!a.approvals);++scenarios;
    assert(!maps&&!descriptors);
    printf("PASS SMD physical mapping: %u host-only cases; 4KiB coalescing/permanent borrowed notification, 16KiB notification rejected, opt-in ADT/dynamic CID, full-page/RAM/aperture checks, physical/virtual/contiguous/cache faults, persistent permit, zero device accesses during create, revocation and cleanup; fake IOKit/authority, not hardware ownership or GPU execution\n",scenarios);
}
