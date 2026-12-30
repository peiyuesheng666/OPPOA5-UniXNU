// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host vnode/IOKit mocks only. No file is opened on a phone.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wreturn-type"
#define main adrenoDmaRegressionMain
#include "adreno_dma.cpp"
#undef main
#pragma GCC diagnostic pop
#include <cerrno>
#include <string>
#include <openssl/sha.h>

static constexpr int EAUTH = 80;
static constexpr int FREAD = 1, O_NONBLOCK = 4, VNODE_LOOKUP_NOFOLLOW = 1;
static constexpr int VREG = 1, UIO_READ = 0, UIO_SYSSPACE = 2;
using vfs_context_t = void *;
struct FakeVnode { unsigned index; };
using vnode_t = FakeVnode *;
struct vnode_attr {
    unsigned va_uid, va_mode, va_nlink, supported;
    uint64_t va_data_size;
};
#define VATTR_INIT(a) do { *(a) = {}; } while (0)
#define VATTR_WANTED(a, n) ((void)(a))
#define VATTR_IS_SUPPORTED(a, n) ((a)->supported == 15)
static FakeVnode nodes[] = {{0}, {1}};
static std::vector<uint8_t> disk[2];
static unsigned opens, reads, closes, mallocs, frees, outstanding;
static int openError, attrError, readError, closeError;
static bool badType, missingAttr, shortRead, failMalloc;
static unsigned uid = 0, mode = 0600, links = 1;
static int sizeDelta;
static vfs_context_t vfs_context_kernel() { return reinterpret_cast<void *>(1); }
static void *vfs_context_ucred(vfs_context_t c) { assert(c == vfs_context_kernel()); return c; }
static void *vfs_context_proc(vfs_context_t c) { return vfs_context_ucred(c); }
static int vnode_open(const char *path, int flags, int cmode, int lookup,
                      vnode_t *vp, vfs_context_t ctx) {
    assert(flags == (FREAD | O_NONBLOCK) && cmode == 0 && lookup == VNODE_LOOKUP_NOFOLLOW);
    assert(ctx == vfs_context_kernel());
    ++opens;
    const unsigned index = std::string(path) == "/private/var/firmware/adreno/a530_pm4.fw" ? 0 : 1;
    if (index) assert(std::string(path) == "/private/var/firmware/adreno/a530_pfp.fw");
    if (openError) return openError;
    *vp = &nodes[index]; return 0;
}
static int vnode_vtype(vnode_t) { return badType ? 2 : VREG; }
static int vnode_getattr(vnode_t vp, vnode_attr *a, vfs_context_t) {
    *a = {uid, mode, links, missingAttr ? 0u : 15u,
          static_cast<uint64_t>(disk[vp->index].size() + sizeDelta)};
    return attrError;
}
static int vn_rdwr(int io, vnode_t vp, char *output, int count, uint64_t offset,
                   int segment, int flags, void *, int *residual, void *) {
    assert(io == UIO_READ && offset == 0 && segment == UIO_SYSSPACE && flags == 0);
    assert(size_t(count) == disk[vp->index].size());
    ++reads;
    const int actual = shortRead ? count - 4 : count;
    memcpy(output, disk[vp->index].data(), actual);
    *residual = count - actual;
    return readError;
}
static int vnode_close(vnode_t, int flags, vfs_context_t) {
    assert(flags == FREAD); ++closes; return closeError;
}
static void *IOMalloc(size_t bytes) {
    ++mallocs;
    if (failMalloc) return nullptr;
    ++outstanding; return malloc(bytes);
}
static void IOFree(void *memory, size_t bytes) {
    assert(bytes == disk[0].size() || bytes == disk[1].size());
    assert(outstanding);--outstanding;++frees;free(memory);
}
#define PBAM_ADRENO_FILE_HOST_TEST 1
#include "../../drivers/pbam00/iokit/Kernel/PbamAdrenoFirmwareFile.h"

static void resetFiles() {
    assert(!outstanding);
    opens = reads = closes = mallocs = frees = 0;
    openError = attrError = readError = closeError = 0;
    badType = missingAttr = shortRead = failMalloc = false;
    uid = 0; mode = 0600; links = 1; sizeDelta = 0;
}
static void failure(int expected, unsigned wantedCloses, unsigned wantedReads) {
    PbamAdrenoFirmwareFile file;
    assert(file.load(PbamAdrenoFirmwareFile::Kind::Pm4) == expected);
    assert(!file.data() && !file.size() && !outstanding);
    assert(closes == wantedCloses && reads == wantedReads);
}
static std::string output;
static void pbam_usb_puts(const char *s) { output += s; }
// The Python runner appends stage_gpu_memory verbatim from production.
static void stage_gpu_memory(void);
int main(int argc, char **argv) {
    assert(argc == 2 || argc == 4);
    const bool local = argc == 4;
    if (local) {
        for (unsigned i = 0; i < 2; ++i) {
            std::ifstream f(argv[i + 2], std::ios::binary); assert(f.good());
            disk[i] = {std::istreambuf_iterator<char>(f), {}};
        }
    } else { disk[0].resize(19572); disk[1].resize(16144); }
    assert(disk[0].size() == 19572 && disk[1].size() == 16144);
    const std::string scenario = argv[1];
    if (scenario == "loader") {
        resetFiles();
        { PbamAdrenoFirmwareFile f; assert(f.load(static_cast<PbamAdrenoFirmwareFile::Kind>(99)) == EINVAL); assert(!opens); }
        resetFiles();openError=ENOENT;failure(ENOENT,0,0);
        resetFiles();attrError=EIO;failure(EIO,1,0);
        resetFiles();badType=true;failure(EAUTH,1,0);
        resetFiles();missingAttr=true;failure(EAUTH,1,0);
        resetFiles();uid=501;failure(EAUTH,1,0);
        for (unsigned m : {0400u,0644u,0666u,04600u}) {resetFiles();mode=m;failure(EAUTH,1,0);}
        resetFiles();links=2;failure(EAUTH,1,0);
        resetFiles();sizeDelta=-4;failure(EAUTH,1,0);
        resetFiles();failMalloc=true;failure(ENOMEM,1,0);
        resetFiles();readError=EIO;failure(EIO,1,1);
        resetFiles();shortRead=true;failure(EIO,1,1);
        resetFiles();disk[0][20]^=1;failure(EAUTH,1,1);disk[0][20]^=1;
        if (local) {
            resetFiles();closeError=EIO;failure(EIO,1,1);
            for (auto kind : {PbamAdrenoFirmwareFile::Kind::Pm4,PbamAdrenoFirmwareFile::Kind::Pfp}) {
                resetFiles();
                { PbamAdrenoFirmwareFile f;
                  assert(f.load(kind)==0 && f.data() && f.size()==disk[kind==PbamAdrenoFirmwareFile::Kind::Pm4?0:1].size());
                  assert(f.load(kind)==EBUSY && opens==1 && closes==1 && outstanding==1); }
                assert(outstanding==0 && frees==1);
            }
        } else { resetFiles();failure(EAUTH,1,1); }
        puts("PASS production fixed-path vnode loader: attr/type/owner/mode/link/size/allocation/read/digest/close failures and balanced cleanup; host mocks only");
        return 0;
    }
    assert(local);
    reset();resetFiles();physicalBits=32;
    if (scenario=="success16k") adrenoTestPageMask=16383;
    if (scenario=="input-retry") {
        openError=ENOENT;stage_gpu_memory();
        assert(!allocations && !outstanding && output.find("errno=2 cpu_prepared=0")!=std::string::npos);
        resetFiles();output.clear();
    }
    unsigned faultIndex=0;
    if (scenario.rfind("alloc-",0)==0) failAlloc=faultIndex=unsigned(std::stoul(scenario.substr(6)));
    if (scenario.rfind("prepare-",0)==0) failPrepare=faultIndex=unsigned(std::stoul(scenario.substr(8)));
    if (scenario.rfind("flush-",0)==0) failFlush=faultIndex=unsigned(std::stoul(scenario.substr(6)));
    stage_gpu_memory();
    assert(opens==2 && closes==2 && reads==2 && !outstanding && frees==2);
    const unsigned before=allocations;
    if (faultIndex) {
        assert(live.empty() && !barriers);
        assert(output.find("cpu_prepared=0 root=0x0 pm4_words=0 pfp_words=0 execution=unverified")!=std::string::npos);
        output.clear();stage_gpu_memory();
        assert(output.find("previous DMA attempt failed; reboot required")!=std::string::npos);
    } else {
        assert(live.size()==5 && allocations==5 && prepares==5 && flushes==5 && barriers==1);
        assert(output.find("cpu_prepared=1 root=0x80200000 pm4_words=4892 pfp_words=4035 execution=unverified")!=std::string::npos);
        // Check production table contents and payload bytes via the DMA model.
        auto *root=reinterpret_cast<uint64_t *>(live[0]->storage);
        uint64_t pa=root[0]&0x0000fffffffff000ULL;
        auto *middle=reinterpret_cast<const uint64_t *>(atPhysical(pa));
        for (unsigned i=0;i<2;++i) {
            uint64_t iova=i?Memory::PfpIova:Memory::Pm4Iova;
            auto *leafTable=reinterpret_cast<const uint64_t *>(atPhysical(middle[(iova>>21)&511]&0x0000fffffffff000ULL));
            const uint64_t entry=leafTable[(iova>>12)&511];
            assert((entry&4095)==0xec3);
            assert(!memcmp(atPhysical(entry&0x0000fffffffff000ULL),disk[i].data()+4,disk[i].size()-4));
        }
        output.clear();stage_gpu_memory();
        assert(output.find("retained cpu_prepared=1 execution=unverified")!=std::string::npos);
    }
    assert(allocations==before && opens==2);  // Second command never reloads/reallocates.
    printf("PASS production gpu stage %s: actual pinned local bytes with mocked vnode/IOKit; NO real DMA/GPU execution\n",scenario.c_str());
}
