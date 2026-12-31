// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../../drivers/pbam00/iokit/Kernel/PbamSmdMappedIo.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <vector>
using M = PbamSmdMappedIo;
using C = PbamSmdPacketChannel;
using D = C::Direction;
using F = C::Field;
using R = C::Result;
static unsigned checks;
static void expect(bool b) { ++checks; assert(b); }
struct Authority : M::Authority {
    bool entered = false, busy = false, reconciled = true, revoked = false, lie = false;
    const void *owner = nullptr;
    unsigned claims = 0, acquires = 0, releases = 0, leaves = 0;
    bool tryEnter() override { if (busy || entered) return false; entered = true; return true; }
    void leave() override { expect(entered); entered = false; ++leaves; }
    bool claimReconciled(const void *p) override {
        expect(entered); ++claims;
        if (!reconciled || owner) return false;
        if (!lie) owner = p;
        return true;
    }
    bool owns(const void *p) const override { return entered && !revoked && owner == p; }
    void acquire() override { expect(entered && owner && !revoked); ++acquires; }
    void release() override { expect(entered && owner && !revoked); ++releases; }
};
struct Storage {
    alignas(4) uint8_t info[96] = {}, fifo[1024] = {};
    alignas(4) uint32_t notification = 0xfedcba98;
    M::View i(bool words) { return {info, words ? 88u : 40u}; }
    M::View f(unsigned half=64) { return {fifo, half*2u}; }
    M::View n() { return {&notification, 4}; }
    void put(D d, F f, bool words, uint32_t value) {
        unsigned o = C::fieldOffset(d,f,words);
        unsigned n = C::fieldBytes(f,words);
        for(unsigned b=0;b<n;++b) info[o+b]=uint8_t(value>>(8u*b));
    }
    uint32_t get(D d,F f,bool words) {
        uint32_t v=0; unsigned o=C::fieldOffset(d,f,words), n=C::fieldBytes(f,words);
        for(unsigned b=0;b<n;++b) v|=uint32_t(info[o+b])<<(8u*b);
        return v;
    }
};
static void invalidViews() {
    for(unsigned which=0;which<15;++which) {
        Authority a; Storage s; auto i=s.i(false),f=s.f(),n=s.n(); unsigned half=64;
        if(which==0)i.address=nullptr;
        if(which==1)i.address=s.info+1;
        if(which==2)i.bytes=39;
        if(which==3)f.bytes=127;
        if(which==4)n.bytes=8;
        if(which==5)f.address=s.info;
        if(which==6)n.address=s.fifo+4;
        if(which==7)n.address=s.info+36;
        if(which==8)i.address=reinterpret_cast<volatile void *>(UINTPTR_MAX-3);
        if(which==9)half=0;
        if(which==10)half=16;
        if(which==11)half=63;
        if(which==12)half=UINT32_MAX;
        if(which==13)f.address=s.fifo+1;
        if(which==14)n.address=reinterpret_cast<volatile void *>(UINTPTR_MAX-3);
        M io(a,i,f,n,half,false); uint32_t value=99; uint8_t b[8]={};
        expect(!io.valid()&&!io.tryEnter()&&!io.claimReconciled());
        expect(!io.read(D::Tx,F::State,value)&&value==99);
        expect(!io.write(D::Tx,F::State,1)&&!io.writeTx(0,b,4)&&!io.readRx(0,b,4));
        expect(!io.notify()&&s.notification==0xfedcba98&&!a.claims&&!a.entered);
        io.acquire();io.release();io.leave();expect(!a.acquires&&!a.releases&&!a.leaves);
    }
}
static void widthsAndOwnership() {
    for(bool word:{false,true}) {
        Authority a; Storage s; M io(a,s.i(word),s.f(),s.n(),64,word);
        expect(io.valid()); uint32_t value=91; uint8_t b[12]={};
        expect(!io.read(D::Tx,F::State,value)&&value==91&&!io.notify());
        a.busy=true;expect(!io.tryEnter());a.busy=false;expect(io.tryEnter()&&!io.tryEnter());
        expect(!io.writeTx(0,b,4));a.reconciled=false;
        expect(!io.claimReconciled()&&!io.notify());a.reconciled=true;expect(io.claimReconciled());
        for(D d:{D::Tx,D::Rx})for(unsigned fi=0;fi<=10;++fi) {
            F f=static_cast<F>(fi); memset(s.info,0xa5,sizeof(s.info));
            unsigned width=C::fieldBytes(f,word),off=C::fieldOffset(d,f,word);
            uint32_t v=width==1?0xabu:0x12345678u;s.put(d,f,word,v);
            expect(io.read(d,f,value)&&value==v);
            const bool owned=d==D::Tx?f!=F::Tail:f==F::Tail||f==F::HeadFlag||f==F::StateFlag;
            uint8_t before[96];memcpy(before,s.info,96);
            v=f==F::State?2u:f>=F::Dsr&&f<=F::BlockRead?1u:12u;
            expect(io.write(d,f,v)==owned);
            for(unsigned k=0;k<96;++k)expect(s.info[k]==(owned&&k>=off&&k<off+width?uint8_t(v>>(8u*(k-off))):before[k]));
        }
        expect(!io.read(static_cast<D>(99),F::State,value));
        expect(!io.read(D::Tx,static_cast<F>(99),value));
        expect(!io.write(D::Tx,F::Dsr,2)&&!io.write(D::Tx,F::State,7));
        expect(!io.write(D::Tx,F::Head,64));
        expect(io.write(D::Tx,F::Head,3)==!word);
        uint8_t guard[12];memset(guard,0xcc,sizeof(guard));
        expect(!io.readRx(63,guard,2)&&!io.readRx(64,guard,1));
        expect(!io.writeTx(0,nullptr,4)&&!io.writeTx(0,guard,0));
        expect(!io.writeTx(0,reinterpret_cast<void *>(UINTPTR_MAX-1),4));
        expect(!io.writeTx(0,s.info,4)&&!io.readRx(0,s.fifo,4));
        expect(!io.read(D::Tx,F::State,*reinterpret_cast<uint32_t *>(s.info+32)));
        expect(!io.read(D::Tx,F::State,s.notification));
        expect(!io.readRx(0,&s.notification,4));
        expect(io.writeTx(1,guard,4)==!word);expect(io.readRx(0,guard,3)==!word);
        io.acquire();io.release();expect(a.acquires==1&&a.releases==1);
        expect(io.notify()&&s.notification==1); // exact mask, not old-value OR
        a.revoked=true;value=91;
        expect(!io.read(D::Tx,F::Head,value)&&value==91&&!io.write(D::Tx,F::Head,4));
        expect(!io.notify()&&!io.readRx(0,guard,4)&&!io.writeTx(0,guard,4));
        io.acquire();io.release();expect(a.acquires==1&&a.releases==1);
        io.leave();expect(!a.entered); // no lease release: authority retains owner
        expect(a.owner==&io);
    }
    Authority a;Storage s;a.lie=true;M io(a,s.i(false),s.f(),s.n(),64,false);
    expect(io.tryEnter()&&!io.claimReconciled()&&!io.notify());
    a.lie=false;expect(!io.claimReconciled()&&a.claims==1);io.leave();
}
static void copies() {
    for(bool words:{false,true}) {
        Authority a;Storage s;M io(a,s.i(words),s.f(512),s.n(),512,words);
        expect(io.tryEnter()&&io.claimReconciled());
        // Deliberately unaligned caller buffers; device words remain aligned.
        uint8_t input[258],output[258];for(unsigned k=0;k<258;++k)input[k]=uint8_t(k^0x5a);
        for(unsigned off=0;off<512;off+=words?4:1) {
            unsigned max=512-off;
            for(unsigned count=words?4:1;count<=max&&count<=252;count+=words?4:1) {
                memset(s.fifo,0x99,sizeof(s.fifo));memset(output,0xcc,sizeof(output));
                expect(io.writeTx(off,input+1,count));
                for(unsigned k=0;k<1024;++k)expect(s.fifo[k]==(k>=off&&k<off+count?input[k-off+1]:0x99));
                memcpy(s.fifo+512+off,input+1,count);
                expect(io.readRx(off,output+1,count));
                expect(!memcmp(input+1,output+1,count)&&output[0]==0xcc&&output[count+1]==0xcc);
            }
        }
        io.leave();
    }
}
static void recycledAddress() {
    Authority a;Storage s;alignas(M) uint8_t memory[sizeof(M)];
    M *first = new (memory) M(a,s.i(false),s.f(),s.n(),64,false);
    expect(first->tryEnter()&&first->claimReconciled());first->leave();first->~M();
    M *second = new (memory) M(a,s.i(false),s.f(),s.n(),64,false);
    expect(second->tryEnter()&&!second->claimReconciled()&&!second->notify());
    second->leave();second->~M();expect(a.claims==2&&a.owner==memory);
}
static void ownerIntegration() {
    for(bool words:{false,true}) {
        Authority a;Storage s;
        auto io=std::make_unique<M>(a,s.i(words),s.f(),s.n(),64,words);C c(*io);
        expect(c.configure(64,words)==R::Ok&&c.open(100,1000)==R::Pending);
        expect(s.get(D::Tx,F::State,words)==1&&s.notification==1);
        s.put(D::Rx,F::State,words,1);expect(c.poll(101)==R::Pending);
        s.put(D::Rx,F::State,words,2);expect(c.poll(102)==R::Ok);
        uint8_t input[6]={0,1,2,3,4,5},output[8]={};size_t bytes=99;
        expect(c.send(input+1,4,103)==R::Ok);expect(s.get(D::Tx,F::Head,words)==24);
        expect(s.fifo[0]==4&&!memcmp(s.fifo+20,input+1,4));
        uint8_t packet[24]={4};memcpy(packet+20,input+1,4);memcpy(s.fifo+64,packet,24);
        s.put(D::Rx,F::Head,words,24);expect(c.receive(output+1,6,bytes,104)==R::Ok&&bytes==4);
        expect(!memcmp(output+1,input+1,4)&&s.get(D::Rx,F::Tail,words)==24);
        // Another backend, including after the first object is destroyed, must
        // not obtain this persistent fake lease. Real recovery remains unbuilt.
        M second(a,s.i(words),s.f(),s.n(),64,words);expect(second.tryEnter());
        expect(!second.claimReconciled()&&!second.notify());second.leave();
        const void *claimed=a.owner;io.reset();expect(a.owner==claimed);
        expect(second.tryEnter()&&!second.claimReconciled());second.leave();
    }
}
int main() {
    invalidViews();widthsAndOwnership();copies();recycledAddress();ownerIntegration();
    printf("PASS SMD mapped-access host assertions=%u; no physical mappings/IRQ/phone execution\n",checks);
}
