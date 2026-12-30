// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../../drivers/pbam00/iokit/Kernel/PbamSmem11.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <limits.h>
using S = PbamSmem11;
using R = S::Result;
static void put(uint8_t *p, uint32_t v) {
    for (unsigned i=0; i<4; ++i) p[i]=uint8_t(v>>(8*i));
}
struct Fixture {
    uint8_t header[S::HeaderBytes]{};
    uint8_t first[S::TableBytes]{}, second[S::TableBytes]{};
    S::Region regions[2]{{0x86300000u,0x100000u},{0x60000u,0x8000u}};
    S::View tables[2]{{first,sizeof(first)},{nullptr,0}};
    Fixture() {
        put(header+64+7*4,0xb0000u); put(header+192,1);
        item(13,0x4000,2048); item(18,0x5000,40); item(342,0x6000,2048);
        channel(0,9,4,15|512,1);
    }
    S::View view() const { return {header,sizeof(header)}; }
    uint8_t *toc(uint32_t n) { return header+208+16*n; }
    void item(uint32_t n,uint32_t off,uint32_t bytes,uint32_t aux=0) {
        auto *p=toc(n);put(p,1);put(p+4,off);put(p+8,bytes);put(p+12,aux);
    }
    void channel(unsigned table,unsigned slot,uint32_t cid,uint32_t flags,uint32_t refs) {
        auto *p=(table?second:first)+32*slot;
        memset(p,0,32);memcpy(p,"rpm_requests",12);
        put(p+20,cid);put(p+24,flags);put(p+28,refs);
    }
    R find(S::Channel &out) const { return S::findRpm(view(),regions,2,tables,out); }
};
static void rejected(const Fixture &f,R expected) {
    S::Channel out; memset(&out,0xa5,sizeof(out));
    uint8_t saved[sizeof(out)];memcpy(saved,&out,sizeof(out));
    assert(f.find(out)==expected); assert(!memcmp(saved,&out,sizeof(out)));
}
int main() {
    Fixture f; S::Channel out{}; S::Span span{};
    assert(f.find(out)==R::Ok);
    assert(out.cid==4 && out.slot==9 && out.tableItem==13);
    assert(out.infoItem==18 && out.fifoItem==342 && out.info.physical==0x86305000u);
    assert(out.fifoBytesPerDirection==1024 && !out.wordFlags);
    // Every table/CID/flag-width/region combination; no fixed live CID/address.
    for (unsigned t=0;t<2;++t) for (unsigned cid=0;cid<64;++cid)
    for (unsigned word=0;word<2;++word) for (unsigned aux=0;aux<2;++aux) {
        Fixture x;memset(x.first,0,sizeof(x.first));
        if (t) { put(x.toc(13),0);x.tables[0]={nullptr,0};
            x.tables[1]={x.second,sizeof(x.second)};x.item(266,0x4800,2048); }
        x.channel(t,63-cid,cid,15|512,1);
        x.item((t?138:14)+cid,aux?0:0x5000,word?88:40,aux?0x60003:0);
        x.item((t?202:338)+cid,aux?0x1000:0x6000,2048,aux?0x60002:0);
        assert(x.find(out)==R::Ok);
        assert(out.cid==cid && out.slot==63-cid && out.tableItem==(t?266u:13u));
        assert(out.wordFlags==bool(word) && out.info.region==aux && out.fifo.region==aux);
        assert(out.info.physical==(aux?0x60000u:0x86305000u));
    }
    { Fixture x; put(x.header+64+28,0xc0000); rejected(x,R::Unsupported); }
    { Fixture x; put(x.header+192,0); rejected(x,R::Uninitialized); }
    { Fixture x; put(x.header+204,1); rejected(x,R::Uninitialized); }
    { Fixture x; put(x.toc(13),0); rejected(x,R::Invalid); }
    { Fixture x; x.tables[0]={nullptr,0}; rejected(x,R::SnapshotMissing); }
    { Fixture x; x.tables[0].bytes=2047; rejected(x,R::SnapshotMissing); }
    { Fixture x; x.tables[0].bytes=2049; rejected(x,R::Bounds); }
    { Fixture x; x.item(13,0x4000,2040); rejected(x,R::Bounds); }
    { Fixture x; x.item(13,0x4001,2048); rejected(x,R::Bounds); }
    { Fixture x; x.item(13,0x4000,2048,0x70000); rejected(x,R::UnknownRegion); }
    { Fixture x; x.item(13,0x100000,2048); rejected(x,R::Bounds); }
    { Fixture x; x.item(13,0xfffffff8,2048); rejected(x,R::Bounds); }
    { Fixture x; x.item(13,0x4000,0xfffffff8); rejected(x,R::Bounds); }
    { Fixture x; x.item(13,0,2048); rejected(x,R::Bounds); }
    { Fixture x; x.item(18,0x5000,48); rejected(x,R::Unsupported); }
    { Fixture x; x.item(342,0x6000,2056); rejected(x,R::Unsupported); }
    { Fixture x; x.item(342,0x6000,32); rejected(x,R::Unsupported); }
    { Fixture x; x.item(342,0x5000,2048); rejected(x,R::Overlap); }
    { Fixture x; x.item(18,0x4000,40); rejected(x,R::Overlap); }
    { Fixture x; x.item(342,0x4000,2048); rejected(x,R::Overlap); }
    { Fixture x; x.channel(0,9,64,15|512,1); rejected(x,R::Bounds); }
    { Fixture x; x.channel(0,9,UINT_MAX,15|512,1); rejected(x,R::Bounds); }
    { Fixture x; x.channel(0,9,4,15|256,1); rejected(x,R::Unsupported); }
    { Fixture x; x.channel(0,9,4,15|768,1); rejected(x,R::Unsupported); }
    { Fixture x; x.channel(0,10,4,15|512,1); rejected(x,R::Ambiguous); }
    { Fixture x; x.item(266,0x4800,2048);x.tables[1]={x.second,sizeof(x.second)};
        x.channel(1,0,4,15|512,1);rejected(x,R::Ambiguous); }
    { Fixture x; x.item(266,0x4000,2048);x.tables[1]={x.second,sizeof(x.second)};
        rejected(x,R::Overlap); }
    { Fixture x; x.channel(0,9,4,15|512,0); rejected(x,R::NotFound); }
    { Fixture x; x.first[9*32+12]='x'; rejected(x,R::NotFound); }
    { Fixture x; memset(x.first+9*32,'x',20); rejected(x,R::NotFound); }
    { Fixture x; x.first[9*32]=0; rejected(x,R::NotFound); }
    // Matching names on other processor edges must not resolve their invalid
    // CID or unknown-region allocations; they are outside APPS ownership.
    { Fixture x; x.channel(0,10,UINT_MAX,6|512,1);assert(x.find(out)==R::Ok); }
    { Fixture x; x.channel(0,9,UINT_MAX,6|512,1);rejected(x,R::NotFound); }
    { Fixture x; put(x.toc(18),0);rejected(x,R::Missing); }
    { Fixture x; put(x.toc(342),0);rejected(x,R::Missing); }
    { Fixture x; x.regions[1]=x.regions[0];rejected(x,R::Overlap); }
    { Fixture x; x.regions[1]={0x86301000u,0x1000};rejected(x,R::Overlap); }
    { Fixture x; x.regions[1].bytes=UINT64_MAX;rejected(x,R::Invalid); }
    { Fixture x; x.regions[1].physical=UINT64_MAX;rejected(x,R::Invalid); }
    { Fixture x; x.regions[0].bytes=S::HeaderBytes-1;rejected(x,R::Bounds); }
    { Fixture x; x.regions[1].physical=0;rejected(x,R::Invalid); }
    { Fixture x; x.regions[1].physical=0x60001;rejected(x,R::Invalid); }
    { Fixture x; x.item(18,0x7fd8,40,0x60001);assert(x.find(out)==R::Ok);
        assert(out.info.physical==0x67fd8);x.item(18,0x7fe0,40,0x60001);
        rejected(x,R::Bounds); }
    assert(S::validate({nullptr,0},f.regions,2)==R::Invalid);
    assert(S::validate(f.view(),nullptr,2)==R::Invalid);
    assert(S::validate(f.view(),f.regions,0)==R::Invalid);
    assert(S::validate(f.view(),f.regions,5)==R::Invalid);
    for (size_t n=0;n<S::HeaderBytes;++n)
        assert(S::validate({f.header,n},f.regions,2)==R::Invalid);
    assert(S::lookup(f.view(),f.regions,2,512,span)==R::Invalid);
    assert(S::lookup(f.view(),f.regions,2,7,span)==R::Invalid);
    // Deterministic malformed snapshot exercise under sanitizers. Every
    // rejected decode preserves output; input snapshots stay byte-identical.
    uint32_t rng=0x450a506u;
    for (unsigned i=0;i<10000;++i) {
        Fixture x;
        rng=rng*1664525u+1013904223u;
        if (i&1) x.header[rng%sizeof(x.header)]^=uint8_t((rng>>24)|1u);
        else x.first[rng%sizeof(x.first)]^=uint8_t((rng>>24)|1u);
        uint8_t before[sizeof(x.header)+sizeof(x.first)];
        memcpy(before,x.header,sizeof(x.header));
        memcpy(before+sizeof(x.header),x.first,sizeof(x.first));
        S::Channel result;memset(&result,0x5a,sizeof(result));
        uint8_t saved[sizeof(result)];memcpy(saved,&result,sizeof(result));
        if (x.find(result)!=R::Ok) assert(!memcmp(saved,&result,sizeof(result)));
        assert(!memcmp(before,x.header,sizeof(x.header)));
        assert(!memcmp(before+sizeof(x.header),x.first,sizeof(x.first)));
    }
    puts("PASS SMEM11 snapshot resolver: 512 table/CID/layout/region combinations, bounds/edge/ambiguity/alias rejection, 8400 truncated headers, 10000 malformed snapshots; no hardware access");
}
