// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../../drivers/pbam00/iokit/Kernel/PbamRpmV0.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <vector>
using C = PbamRpmV0;
using X = PbamRpmV0Exchange;
using R = C::Result;
using E = X::Result;
using S = C::Set;
static const C::Kvp level{C::VoltageLevel,64};
static const uint8_t golden[] = {
    0x72,0x65,0x71,0, 32,0,0,0, 1,0,0,0, 0,0,0,0,
    0x73,0x6d,0x70,0x61, 2,0,0,0, 12,0,0,0,
    0x76,0x6c,0x76,0x6c, 4,0,0,0, 64,0,0,0
};
static const uint8_t success[] = {
    0x72,0x65,0x71,0, 12,0,0,0, 0x6d,0x73,0x67,0x23, 4,0,0,0, 1,0,0,0
};
static void put(std::vector<uint8_t> &p, size_t offset, uint32_t n) {
    for (unsigned i=0;i<4;++i) p.at(offset+i)=uint8_t(n>>(8*i));
}
static std::vector<uint8_t> ack(uint32_t id=1) {
    std::vector<uint8_t> p(success,success+sizeof(success)); put(p,16,id);return p;
}
static void addTlv(std::vector<uint8_t> &p,uint32_t tag,const void *data,size_t bytes) {
    const size_t at=p.size(); p.resize(at+8+((bytes+3)&~size_t(3)),0);
    put(p,at,tag);put(p,at+4,uint32_t(bytes));memcpy(p.data()+at+8,data,bytes);
    put(p,4,uint32_t(p.size()-8));
}
static void requests() {
    uint8_t out[270];memset(out,0xaa,sizeof(out)); size_t n=0;
    assert(C::request(1,S::Active,C::Smpa,2,&level,1,out+1,252,n)==R::Ok);
    assert(n==sizeof(golden) && !memcmp(out+1,golden,n) && out[0]==0xaa && out[n+1]==0xaa);
    C::Kvp both[]={{C::VoltageLevel,128},{C::SoftwareEnable,1}};
    assert(C::request(0x12345678,S::Sleep,C::Smpa,2,both,2,out,252,n)==R::Ok);
    assert(n==52 && out[8]==0x78 && out[9]==0x56 && out[10]==0x34 && out[11]==0x12);
    assert(out[4]==44 && out[12]==1 && out[24]==24 && out[48]==1);
    C::Kvp kvps[19];for(unsigned i=0;i<19;++i)kvps[i]={i+1,i};
    assert(C::request(1,S::Active,C::Smpa,2,kvps,18,out,252,n)==R::Ok && n==244);
    auto reject=[&](uint32_t id,S set,uint32_t resource,const C::Kvp *k,size_t count,void *dst,size_t cap){
        memset(out,0xaa,sizeof(out)); n=999;
        assert(C::request(id,set,resource,2,k,count,dst,cap,n)==R::Invalid && !n);
        for(auto b:out)assert(b==0xaa);
    };
    reject(0,S::Active,C::Smpa,&level,1,out,252);
    reject(1,static_cast<S>(3),C::Smpa,&level,1,out,252);
    reject(1,S::Active,0,&level,1,out,252);
    reject(1,S::Active,C::Smpa,nullptr,1,out,252);
    reject(1,S::Active,C::Smpa,&level,0,out,252);
    reject(1,S::Active,C::Smpa,kvps,19,out,252);
    reject(1,S::Active,C::Smpa,&level,SIZE_MAX,out,252);
    reject(1,S::Active,C::Smpa,&level,1,nullptr,252);
    reject(1,S::Active,C::Smpa,&level,1,out,39);
    C::Kvp duplicate[]={{1,1},{1,2}}, zero{0,1};
    reject(1,S::Active,C::Smpa,duplicate,2,out,252);
    reject(1,S::Active,C::Smpa,&zero,1,out,252);
    // Overlap must be rejected before writing the header or reading aliased KVPs.
    alignas(C::Kvp) uint8_t same[252]={}; auto *overlap=reinterpret_cast<C::Kvp *>(same);
    overlap[0]=level;uint8_t saved[252];memcpy(saved,same,252);
    assert(C::request(1,S::Active,C::Smpa,2,overlap,1,same,252,n)==R::Invalid && !n);
    assert(!memcmp(saved,same,252));
    puts("PASS request golden bytes, bounds, wire sets, duplicate keys, unaligned/overlap outputs");
}
static void responses() {
    C::Ack a;a.id=99;
    assert(C::response(success,sizeof(success),1,a)==R::Ok && a.id==1 && a.error==C::RemoteError::None);
    a.id=99;
    assert(C::response(success,sizeof(success),2,a)==R::Stale && a.id==99);
    for(size_t n=0;n<sizeof(success);++n){
        std::vector<uint8_t> p(success,success+n);
        assert(C::response(p.data(),p.size(),1,a)==R::Malformed && a.id==99);
    }
    assert(C::response(nullptr,20,1,a)==R::Malformed);
    assert(C::response(success,20,0,a)==R::Malformed);
    std::vector<uint8_t> odd(success,success+20);odd.push_back(0);
    assert(C::response(odd.data(),odd.size(),1,a)==R::Malformed);
    auto invalid=[&](std::vector<uint8_t> p){
        C::Ack before;before.id=99;
        assert(C::response(p.data(),p.size(),1,before)==R::Malformed && before.id==99);
    };
    for(size_t at:{size_t(0),size_t(4),size_t(8),size_t(12),size_t(16)}){
        auto p=ack();put(p,at,0);invalid(p);
        if(at!=16){p=ack();put(p,at,UINT32_MAX);invalid(p);}
    }
    {auto p=ack();uint32_t id=1;addTlv(p,C::MessageIdTag,&id,4);invalid(p);}
    {auto p=ack();uint32_t id=1;addTlv(p,0x1234,&id,4);invalid(p);}
    {auto p=ack();p.resize(24,0);put(p,4,16);invalid(p);}
    {auto p=ack();p.resize(256,0);put(p,4,248);invalid(p);}
    const char text[]="resource does not exist";
    for(size_t n:{sizeof(text)-1,sizeof(text),sizeof(text)+1}){
        auto p=ack();uint8_t padded[32]={};memcpy(padded,text,sizeof(text)-1);
        addTlv(p,C::ErrorTag,padded,n);
        assert(C::response(p.data(),p.size(),1,a)==R::RemoteError);
        assert(a.id==1 && a.error==C::RemoteError::UnsupportedResource && a.errorBytes==n);
        assert(a.text[n]==0 && !memcmp(a.text,text,sizeof(text)-1));
        for(size_t cut=20;cut<p.size();++cut)
            assert(C::response(p.data(),cut,1,a)==R::Malformed);
        auto q=p;addTlv(q,C::ErrorTag,text,sizeof(text));invalid(q);
        q=p;put(q,24,UINT32_MAX);invalid(q);
        q=p;put(q,24,0);invalid(q);
    }
    {auto p=ack();const char empty=0;addTlv(p,C::ErrorTag,&empty,1);
     assert(C::response(p.data(),p.size(),1,a)==R::RemoteError && a.error==C::RemoteError::Rejected);}
    {auto p=ack();char huge[224];memset(huge,'x',sizeof(huge));addTlv(p,C::ErrorTag,huge,sizeof(huge));
     assert(p.size()==252 && C::response(p.data(),p.size(),1,a)==R::RemoteError);
     assert(a.text[224]==0 && a.errorBytes==224);}
    // Valid TLVs in reversed order still require exactly one matching msg#.
    {auto p=ack();p.resize(8);addTlv(p,C::ErrorTag,text,sizeof(text));uint8_t id[4]={1};
     addTlv(p,C::MessageIdTag,id,4);
     assert(C::response(p.data(),p.size(),1,a)==R::RemoteError);}
    // A stale error cannot become the current command's failure or success.
    {auto p=ack(2);addTlv(p,C::ErrorTag,text,sizeof(text));a.id=99;
     assert(C::response(p.data(),p.size(),1,a)==R::Stale && a.id==99);}
    // Byte alignment is irrelevant to a bounded little-endian decoder.
    {std::vector<uint8_t> p(21);memcpy(p.data()+1,success,20);
     assert(C::response(p.data()+1,20,1,a)==R::Ok);}
    uint32_t rng=0x6789abcd;
    for(unsigned trial=0;trial<20000;++trial){
        auto p=ack();rng=rng*1664525u+1013904223u;p.resize(rng%270);
        for(auto &b:p){rng=rng*1664525u+1013904223u;b=uint8_t(rng>>24);}
        C::Ack untouched;untouched.id=99;
        auto rc=C::response(p.data(),p.size(),1,untouched);
        assert(rc==R::Malformed && untouched.id==99);
    }
    puts("PASS ACK success/error/padding/ID matching, every truncation, unknown/duplicate TLVs, 20000 malformed packets");
}
static void exchanges() {
    auto begin=[](X &x,uint64_t now=100,uint32_t timeout=10){
        return x.begin(S::Active,C::Smpa,2,&level,1,now,timeout);
    };
    X x;
    assert(begin(x)==E::StateError);
    assert(x.configure(1)==E::Invalid && x.configure(0,0)==E::Invalid);
    assert(x.configure(0)==E::Ok && x.configure(0)==E::StateError);
    assert(begin(x,100,0)==E::Invalid && begin(x,100,5001)==E::Invalid);
    assert(begin(x,UINT64_MAX-2,10)==E::Invalid);
    assert(begin(x)==E::Ok && x.pendingId()==1 && x.packetBytes()==40);
    assert(!memcmp(x.packet(),golden,40) && !x.ack() && begin(x)==E::Busy);
    auto stale=ack(2);
    assert(x.receive(stale.data(),stale.size(),101)==E::Stale && x.pendingId()==1);
    assert(x.receive(success,20,109)==E::Ok && x.ack() && x.ack()->id==1);
    assert(x.state()==X::State::Complete && !x.packet() && !x.packetBytes() && !x.pendingId());
    assert(x.receive(success,20,109)==E::StateError && x.transportFailed()==E::StateError);
    assert(begin(x,110)==E::Ok && x.pendingId()==2);
    assert(x.receive(success,20,111)==E::Stale);
    auto p=ack(2);const char denied[]="rejected";addTlv(p,C::ErrorTag,denied,sizeof(denied));
    assert(x.receive(p.data(),p.size(),112)==E::RemoteError && x.lastResult()==E::RemoteError);
    assert(x.ack() && x.ack()->error==C::RemoteError::Rejected);
    assert(begin(x,113)==E::Ok && x.pendingId()==3);
    assert(x.poll(123)==E::Timeout && x.state()==X::State::Fault && x.lastResult()==E::Timeout);
    assert(!x.packet() && !x.ack() && begin(x,124)==E::StateError);
    assert(x.configure(0)==E::StateError && x.receive(success,20,124)==E::StateError);
    {X y;assert(y.configure(0)==E::Ok && begin(y)==E::Ok);
     assert(y.receive(success,20,110)==E::Timeout && y.lastResult()==E::Timeout);}
    {X y;assert(y.configure(0)==E::Ok && begin(y)==E::Ok);
     assert(y.poll(99)==E::ClockError && begin(y)==E::StateError);}
    {X y;assert(y.configure(0)==E::Ok && begin(y)==E::Ok);
     assert(y.receive(success,20,101)==E::Ok && begin(y,100)==E::ClockError);}
    {X y;assert(y.configure(0)==E::Ok && begin(y)==E::Ok);
     assert(y.transportFailed()==E::TransportError && !y.packet() && begin(y)==E::StateError);}
    {X y;assert(y.configure(0)==E::Ok && begin(y)==E::Ok);
     auto bad=ack();put(bad,12,UINT32_MAX);
     assert(y.receive(bad.data(),bad.size(),101)==E::Malformed && !y.ack());}
    {X y;assert(y.configure(0,UINT32_MAX)==E::Ok && begin(y)==E::Ok);
     auto last=ack(UINT32_MAX);assert(y.receive(last.data(),last.size(),101)==E::Ok);
     assert(begin(y,102)==E::IdExhausted && !y.packet());}
    puts("PASS sole-owner exchange, busy/stale/replay, rejection, deadline, clock, send failure, fail-closed state, ID exhaustion");
}
int main(){requests();responses();exchanges();return 0;}
