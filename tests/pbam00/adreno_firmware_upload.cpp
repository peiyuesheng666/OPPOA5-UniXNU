// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host-only VFS mocks. No phone I/O and no firmware bytes in this source.
#include <cassert>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <new>
#include <string>
#include <vector>
#include <openssl/sha.h>
static constexpr int EAUTH = 80;
static constexpr int FREAD=1,FWRITE=2,O_NONBLOCK=4,O_CREAT=0x200;
static constexpr int VNODE_LOOKUP_NOFOLLOW=1,VREG=1,UIO_READ=0,UIO_WRITE=1,UIO_SYSSPACE=2;
static constexpr int IO_UNIT=0x100,IO_SYNC=0x80;
using vfs_context_t=void *;
struct FakeVnode {unsigned index;};
using vnode_t=FakeVnode *;
struct vnode_attr {unsigned va_uid,va_mode,va_nlink,supported;uint64_t va_data_size;};
#define VATTR_INIT(a) do {*(a)={};} while(0)
#define VATTR_WANTED(a,n) ((void)(a))
#define VATTR_IS_SUPPORTED(a,n) ((a)->supported==15)
static FakeVnode nodes[]={{0},{1}};
static std::vector<uint8_t> inputs[2],disk[2];
static unsigned opens,reads,writes,closes,uid,mode=0600,links=1;
static int openError,attrError,writeError,closeError;
static bool missingAttr,badType,shortWrite,failMalloc;
static std::map<void *,size_t> live;
static vfs_context_t vfs_context_kernel(){return reinterpret_cast<void *>(1);}
static void *vfs_context_ucred(vfs_context_t c){assert(c==vfs_context_kernel());return c;}
static void *vfs_context_proc(vfs_context_t c){return vfs_context_ucred(c);}
static void *IOMalloc(size_t bytes){
    if(failMalloc)return nullptr;
    void *p=malloc(bytes);assert(p);live[p]=bytes;return p;
}
static void IOFree(void *p,size_t bytes){assert(live.at(p)==bytes);live.erase(p);free(p);}
static int vnode_open(const char *path,int flags,int cmode,int lookup,vnode_t *vp,vfs_context_t ctx){
    assert(ctx==vfs_context_kernel() && lookup==VNODE_LOOKUP_NOFOLLOW);
    assert((flags==(FWRITE|O_CREAT|O_NONBLOCK) && cmode==0600)||
           (flags==(FREAD|O_NONBLOCK) && cmode==0));
    unsigned index=std::string(path)=="/private/var/pbam-adreno-pm4.fw"?0:1;
    if(index)assert(std::string(path)=="/private/var/pbam-adreno-pfp.fw");
    ++opens;if(openError)return openError;*vp=&nodes[index];return 0;
}
static int vnode_vtype(vnode_t){return badType?2:VREG;}
static int vnode_getattr(vnode_t vp,vnode_attr *a,vfs_context_t){
    *a={uid,mode,links,missingAttr?0u:15u,disk[vp->index].size()};return attrError;
}
static int vn_rdwr(int io,vnode_t vp,char *bytes,int count,uint64_t off,int seg,int flags,void *,int *resid,void *){
    assert(off==0 && seg==UIO_SYSSPACE);
    auto &d=disk[vp->index];
    if(io==UIO_WRITE){
        assert(flags==(IO_UNIT|IO_SYNC));++writes;
        const int n=shortWrite?count-4:count;d.resize(n);memcpy(d.data(),bytes,n);*resid=count-n;
        return writeError;
    }
    assert(io==UIO_READ && flags==0 && size_t(count)==d.size());
    ++reads;memcpy(bytes,d.data(),count);*resid=0;return 0;
}
static int vnode_close(vnode_t,int flags,vfs_context_t){assert(flags==FREAD||flags==FWRITE);++closes;return closeError;}
#define PBAM_ADRENO_FILE_HOST_TEST 1
#include "../../drivers/pbam00/iokit/Kernel/PbamAdrenoFirmwareUpload.h"
using Upload=PbamAdrenoFirmwareUpload;
using File=PbamAdrenoFirmwareFile;
using Kind=File::Kind;
static void reset(){
    assert(live.empty());for(auto &d:disk)d.clear();opens=reads=writes=closes=0;
    uid=0;mode=0600;links=1;openError=attrError=writeError=closeError=0;
    missingAttr=badType=shortWrite=failMalloc=false;
}
static std::string asHex(const uint8_t *p,size_t n){
    std::string s;for(size_t i=0;i<n;++i){char x[3];snprintf(x,sizeof(x),"%02X",p[i]);s+=x;}return s;
}
static void fill(Upload &u,unsigned index){
    const auto &b=inputs[index];
    for(size_t i=0;i<b.size();i+=32){size_t n=b.size()-i;if(n>32)n=32;
        assert(u.append(unsigned(i),asHex(b.data()+i,n).c_str())==0);}
    assert(u.received()==b.size());
}
static std::string output;
static void pbam_usb_puts(const char *s){output+=s;}
// Python appends the production string/offset parsers and console handler.
static void handle_gpu_firmware(char **tok,int nt);
static std::string command(const std::string &tail){
    std::string text="gpu fw "+tail;assert(text.size()<127);
    std::vector<char> bytes(text.begin(),text.end());bytes.push_back(0);
    char *tok[6];int n=0;char *p=strtok(bytes.data()," ");
    while(p && n<6){tok[n++]=p;p=strtok(nullptr," ");}
    output.clear();handle_gpu_firmware(tok,n);return output;
}
int main(int argc,char **argv){
    assert(argc==1 || argc==3);const bool local=argc==3;
    for(unsigned i=0;i<2;++i){
        if(local){std::ifstream f(argv[i+1],std::ios::binary);assert(f.good());inputs[i]={std::istreambuf_iterator<char>(f),{}};}
        else inputs[i].resize(i?16144:19572);
    }
    reset();
    {
        Upload u;assert(!u.active() && !u.expected() && !u.received());
        assert(u.append(0,"ab")==EINVAL && u.commit()==EINVAL);
        assert(u.begin(static_cast<Kind>(99))==EINVAL && live.empty());
        failMalloc=true;assert(u.begin(Kind::Pm4)==ENOMEM && !u.active());failMalloc=false;
        assert(u.begin(Kind::Pm4)==0 && u.begin(Kind::Pfp)==EBUSY);
        assert(u.append(0,"")==EINVAL && u.append(0,"a")==EINVAL);
        assert(u.append(0,"az")==EINVAL && u.append(0,std::string(66,'a').c_str())==EINVAL);
        assert(u.append(1,"ab")==EINVAL && !u.received());
        assert(u.append(0,"12x4")==EINVAL && !u.received());
        assert(u.append(0,"Ab")==0 && u.received()==1);
        assert(u.append(0,"Ab")==EINVAL && u.commit()==EINVAL && !opens);
        u.abort();u.abort();assert(live.empty() && !u.active() && !u.received());
    }
    reset();
    {Upload u;assert(u.begin(Kind::Pm4)==0);auto saved=inputs[0][0];inputs[0][0]^=1;fill(u,0);inputs[0][0]=saved;
     assert(u.append(unsigned(u.received()),"00")==EFBIG);assert(u.commit()==EAUTH && !opens && !writes && !reads);}
    assert(live.empty());
    if(local){
        for(unsigned i=0;i<2;++i){reset();{
            Upload u;assert(u.begin(i?Kind::Pfp:Kind::Pm4)==0);fill(u,i);
            assert(u.commit()==0 && !u.active() && live.empty());
            assert(opens==1 && writes==1 && closes==1 && !reads && disk[i]==inputs[i]);
            // Loader consumes installed content separately; commit never reads it back.
            File f;assert(f.load(i?Kind::Pfp:Kind::Pm4)==0 && f.size()==inputs[i].size());
        }assert(live.empty());}
        for(unsigned fault=0;fault<11;++fault){reset();{
            Upload u;assert(u.begin(Kind::Pm4)==0);fill(u,0);
            int expected=EAUTH;bool opened=true,write=false;
            switch(fault){
                case 0:openError=EIO;expected=EIO;opened=false;break;
                case 1:attrError=EIO;expected=EIO;break;
                case 2:badType=true;break;
                case 3:uid=501;break;
                case 4:mode=0644;break;
                case 5:links=2;break;
                case 6:missingAttr=true;break;
                case 7:disk[0].resize(inputs[0].size()+1);break;
                case 8:writeError=EIO;expected=EIO;write=true;break;
                case 9:shortWrite=true;expected=EIO;write=true;break;
                case 10:closeError=EIO;expected=EIO;write=true;break;
            }
            assert(u.commit()==expected && u.active() && u.received()==inputs[0].size());
            assert(opens==1 && closes==unsigned(opened) && writes==unsigned(write) && !reads);
            // Preserve the received bytes and explicitly retry after fixing the cause.
            uid=0;mode=0600;links=1;badType=missingAttr=shortWrite=false;
            openError=attrError=writeError=closeError=0;if(fault==7)disk[0].clear();
            assert(u.commit()==0 && !u.active() && !reads && disk[0]==inputs[0]);
        }assert(live.empty());}
    }
    reset();
    assert(command("status").find("errno=0 active=0 received=0 expected=0")!=std::string::npos);
    assert(command("begin zap").find("errno=22")!=std::string::npos && live.empty());
    assert(command("begin pm4").find("errno=0 active=1 received=0 expected=19572")!=std::string::npos);
    assert(command("data 10000000000000000 ab").find("errno=22")!=std::string::npos);
    assert(command("data 0 12x4").find("errno=22")!=std::string::npos);
    assert(command("data 0x0 aB").find("errno=0 active=1 received=1")!=std::string::npos);
    assert(command("data 0 ab").find("errno=22")!=std::string::npos);
    assert(command("commit").find("errno=22")!=std::string::npos && !opens);
    assert(command("abort").find("errno=0 active=0")!=std::string::npos && live.empty());
    if(local){
        for(unsigned i=0;i<2;++i){
            assert(command(i?"begin pfp":"begin pm4").find("errno=0")!=std::string::npos);
            for(size_t off=0;off<inputs[i].size();off+=32){
                size_t n=inputs[i].size()-off;if(n>32)n=32;char number[16];snprintf(number,sizeof(number),"%zx",off);
                assert(command(std::string("data ")+number+" "+asHex(inputs[i].data()+off,n)).find("errno=0")!=std::string::npos);
            }
            assert(command("commit").find("errno=0 active=0")!=std::string::npos);
            assert(disk[i]==inputs[i] && !reads);
        }
    }
    puts(local?"PASS production firmware upload+console: both local pinned inputs, chunk failures, VFS faults/retries, separate loader consumption; NO phone I/O/readback/GPU":"PASS production firmware upload+console: protocol and pin rejections only; local input success cases not run");
    assert(live.empty());
    return 0;
}
