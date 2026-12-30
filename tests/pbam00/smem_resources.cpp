// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../../drivers/pbam00/iokit/Kernel/PbamSmemResources.h"
#include <cassert>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <string>
#include <vector>
using Key=std::pair<std::string,std::string>;
struct Reader {
    std::map<Key,std::vector<uint8_t>> props;
    std::vector<Key> calls;
    bool null=false;
    bool get(const char *path,const char *name,const void *&p,size_t &bytes) {
        Key key{path,name};calls.push_back(key);
        auto i=props.find(key);if(i==props.end())return false;
        p=null?nullptr:i->second.data();bytes=i->second.size();return true;
    }
};
uint32_t word(const std::vector<uint8_t> &b,size_t &o) {
    assert(o+4<=b.size());uint32_t v=0;
    for(unsigned i=0;i<4;++i)v|=uint32_t(b[o++])<<(8*i);
    return v;
}
size_t parse(const std::vector<uint8_t> &b,size_t o,const std::string &parent,Reader &r,bool root=false) {
    auto n=word(b,o),c=word(b,o);std::map<std::string,std::vector<uint8_t>> props;
    for(uint32_t i=0;i<n;++i) {
        assert(o+36<=b.size());std::string key(reinterpret_cast<const char *>(b.data()+o));o+=32;
        auto size=word(b,o);assert(size<=b.size()-o);
        props[key]={b.begin()+o,b.begin()+o+size};o+=(size+3)&~3u;
    }
    const auto &name=props.at("name");assert(!name.empty()&&!name.back());
    std::string path=root?"/":parent+"/"+std::string(name.begin(),name.end()-1);
    for(const auto &p:props)r.props[{path,p.first}]=p.second;
    for(uint32_t i=0;i<c;++i)o=parse(b,o,path=="/"?"":path,r);
    return o;
}
void poisoned(PbamSmemResources::Config &c) {
    c.regions[0]={0xdead,0xbeef};c.regions[1]={0xcafe,1};
    c.lockPhysical=0xdead;c.lockBytes=0xbeef;c.locks=100;
}
void invalid(Reader &r) {
    PbamSmemResources::Config c;poisoned(c);
    assert(!PbamSmemResources::load(r,c));
    assert(!c.regions[0].physical&&!c.regions[0].bytes&&!c.regions[1].physical&&!c.regions[1].bytes);
    assert(!c.lockPhysical&&!c.lockBytes&&!c.locks);
}
int main(int argc,char **argv) {
    assert(argc==2);std::ifstream f(argv[1],std::ios::binary);
    std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)),{});assert(!b.empty());
    Reader good;assert(parse(b,0,"",good,true)==b.size());
    PbamSmemResources::Config c;assert(PbamSmemResources::load(good,c));
    assert(c.regions[0].physical==0x86300000&&c.regions[0].bytes==0x100000);
    assert(c.regions[1].physical==0x60000&&c.regions[1].bytes==0x8000);
    assert(c.lockPhysical==0x1905000&&c.lockBytes==0x8000&&c.locks==8);
    auto queried=good.calls;assert(queried.size()==11);unsigned scenarios=1;
    for(const auto &key:queried) {
        Reader r=good;r.props.erase(key);invalid(r);++scenarios;
        r=good;r.props[key].pop_back();invalid(r);++scenarios;
        r=good;r.props[key].push_back(0);invalid(r);++scenarios;
        r=good;r.props[key][0]^=0x80;invalid(r);++scenarios;
    }
    Reader r=good;r.null=true;invalid(r);++scenarios;
    // Big-endian Android cells are not accepted as little-endian ADT values.
    r=good;r.props[{"/pbam00-resources","soc-id"}]={0,0,1,0x52};invalid(r);++scenarios;
    PbamSmemResources::RpmConfig rpm;
    good.calls.clear();
    assert(PbamSmemResources::loadRpm(good,rpm));
    assert(rpm.notifyPhysical==0xb011008&&rpm.notifyMask==1&&rpm.interrupt==200);
    auto rpmQueries=good.calls;
    for(const auto &key:rpmQueries) {
        for(unsigned mode=0;mode<4;++mode) {
            r=good;
            if(mode==0)r.props.erase(key);
            if(mode==1)r.props[key].pop_back();
            if(mode==2)r.props[key].push_back(0);
            if(mode==3)r.props[key][0]^=0x80;
            rpm.notifyPhysical=0xdead;rpm.notifyMask=100;rpm.interrupt=1;
            assert(!PbamSmemResources::loadRpm(r,rpm));
            assert(!rpm.notifyPhysical&&!rpm.notifyMask&&!rpm.interrupt&&!rpm.smem.lockPhysical);
            ++scenarios;
        }
    }
    r=good;r.null=true;assert(!PbamSmemResources::loadRpm(r,rpm));++scenarios;
    std::cout<<"PASS "<<scenarios<<" runtime ADT resource rejection/success cases using actual patched ADT fixture; no hardware access\n";
}
