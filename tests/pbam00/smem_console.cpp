// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host harness for the extracted production command, with actual decoders.
#include "PbamSmemResources.h"
#include <cassert>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <map>
#include <new>
#include <string>
#include <vector>

using Bytes = std::vector<uint8_t>;
using Tree = std::map<std::string, std::map<std::string, Bytes>>;
static Tree tree;
static std::string output;
static unsigned allocs = 0, frees = 0, ctors = 0, dtors = 0;
static unsigned lockCalls = 0, creates = 0, captures = 0;
static unsigned discoveries = 0;
static unsigned discoveryResult = 0;
static bool heapFailure = false, lockFailure = false, emptyItems = false;
static void *activeAllocation = nullptr;
static size_t allocationBytes = 0;
static int dtFailure = 0;
using DTEntry = const char *;
constexpr int kSuccess = 0;
static int SecureDTLookupEntry(void *, const char *path, DTEntry *entry) {
    *entry = nullptr;
    if (dtFailure == 1 || !tree.count(path)) return 1;
    if (dtFailure != 2) *entry = path;
    return kSuccess;
}
static int SecureDTGetProperty(DTEntry entry, const char *key,
                               const void **data, unsigned *bytes) {
    assert(entry);
    auto &props = tree.at(entry);
    if (dtFailure == 3 || !props.count(key)) return 1;
    *data = dtFailure == 4 ? nullptr : props.at(key).data();
    *bytes = props.at(key).size();
    return kSuccess;
}
static void *IOMallocZero(size_t bytes) {
    ++allocs;
    assert(bytes > 8400 && !activeAllocation);
    if (heapFailure) return nullptr;
    allocationBytes = bytes;
    return activeAllocation = std::calloc(1, bytes);
}
static void IOFree(void *p, size_t bytes) {
    assert(p && p == activeAllocation && bytes == allocationBytes);
    assert(ctors == dtors);
    ++frees;
    std::free(p);
    activeAllocation = nullptr;
}
struct IOSimpleLock {};
static IOSimpleLock sharedLock;
static IOSimpleLock *IOSimpleLockAlloc() {
    ++lockCalls;
    return lockFailure ? nullptr : &sharedLock;
}
using IOReturn = uint32_t;
constexpr IOReturn kIOReturnSuccess = 0, kIOReturnNotReady = 0xe00002d8;
static IOReturn mapReturn = kIOReturnSuccess;
static unsigned mappingStage = 0;
static const char *mappingNames[] = {
    "invalid_resources", "invalid_pages", "invalid_ram", "lock_ram_alias",
    "header_ram_alias", "capture_bind", "header_descriptor", "header_map",
    "header_geometry", "lock_descriptor", "lock_map", "lock_geometry"
};
static void word(uint8_t *p, uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) p[i] = v >> (8 * i);
}
class PbamSmem11Xnu {
public:
    enum class Result { Ok, NotReady, LocalBusy, RemoteBusy, LostOwnership,
                        Faulted, InvalidHeader };
    struct LockResource { uint64_t physical, bytes; uint32_t locks; };
    struct Snapshot {
        uint8_t bytes[PbamSmem11::HeaderBytes]{};
        bool ready = false;
        Snapshot() { assert(this == activeAllocation); ++ctors; }
        ~Snapshot() { assert(this == activeAllocation); ++dtors; }
        PbamSmem11::View view() const {
            return ready ? PbamSmem11::View{bytes, sizeof(bytes)} :
                           PbamSmem11::View{nullptr, 0};
        }
    };
    struct DiscoveryScratch { uint8_t data[26000]; };
    struct Direction { uint32_t state = 0, flags = 0, tail = 0, head = 0; };
    struct Discovery { PbamSmem11::Channel channel{}; Direction tx{}, rx{}; };
    enum class DiscoveryResult {
        Ok, NotReady, CaptureFailed, InvalidAllocation, NotFound,
        InvalidChannel, MappingFailed, Changing, InvalidInfo
    };
    DiscoveryResult discoverRpm(DiscoveryScratch &, Discovery &out) {
        ++discoveries;
        assert(mapReturn == kIOReturnSuccess);
        out = Discovery{};
        out.channel.tableItem = 13; out.channel.slot = 6; out.channel.cid = 4;
        out.channel.infoItem = 18; out.channel.fifoItem = 342;
        out.channel.wordFlags = false; out.channel.fifoBytesPerDirection = 1024;
        out.tx.state = 2; out.rx.state = 1;
        return static_cast<DiscoveryResult>(discoveryResult);
    }
    static Result next;
    struct CreateDiagnostic {
        PbamSmem11::Region headerPages{0x86300000,0x3000},
                          lockPage{0x1908000,0x1000}, ram{0xa0100000,0x10000000};
    };
    CreateDiagnostic diagnostic;
    unsigned savedStage = 0;
    const CreateDiagnostic &createDiagnostic() const { return diagnostic; }
    const char *createStageName() const { return mappingNames[savedStage]; }
    explicit PbamSmem11Xnu(IOSimpleLock &lock) { assert(&lock == &sharedLock); }
    IOReturn create(const LockResource &lock, const PbamSmem11::Region *r, size_t n) {
        ++creates; savedStage = mappingStage;
        assert(lock.physical == 0x1905000 && lock.bytes == 0x8000 && lock.locks == 8);
        assert(n == 2 && r[0].physical == 0x86300000 && r[0].bytes == 0x100000);
        assert(r[1].physical == 0x60000 && r[1].bytes == 0x8000);
        return mapReturn;
    }
    Result tryCapture(Snapshot &s) {
        assert(mapReturn == kIOReturnSuccess);
        ++captures;
        s.ready = next == Result::Ok;
        if (s.ready) {
            word(s.bytes + 64 + 7 * 4, 0xb0000);
            word(s.bytes + 192, 1);
            if (!emptyItems) {
                const uint32_t ids[] = {13, 266, 18, 342};
                const uint32_t offsets[] = {0x4000, 0x4800, 0x5000, 0x1000};
                const uint32_t lengths[] = {2048, 2048, 40, 2048};
                for (unsigned i = 0; i < 4; ++i) {
                    auto *e = s.bytes + 208 + 16 * ids[i];
                    word(e, 1); word(e + 4, offsets[i]); word(e + 8, lengths[i]);
                    word(e + 12, i == 3 ? 0x60002 : 0);
                }
            }
        }
        return next;
    }
};
PbamSmem11Xnu::Result PbamSmem11Xnu::next = PbamSmem11Xnu::Result::Ok;
static void pbam_usb_puts(const char *line) { output += line; }

// PRODUCTION_CONSOLE

static Bytes number(uint64_t n, unsigned count) {
    Bytes b(count);
    for (unsigned i = 0; i < count; ++i) b[i] = n >> (8 * i);
    return b;
}
static void text(const char *path, const char *key, const char *value) {
    tree[path][key] = Bytes(value, value + std::strlen(value) + 1);
}
static void pair(const char *path, const char *key, uint64_t a, uint64_t b) {
    auto value = number(a, 8), tail = number(b, 8);
    value.insert(value.end(), tail.begin(), tail.end());
    tree[path][key] = value;
}
static void fixture() {
    text("/", "compatible", "qcom,sdm450");
    text("/chosen", "darwin-board", "pbam00");
    text("/pbam00-resources", "compatible", "pbam00,smem-metadata-v1");
    tree["/pbam00-resources"]["soc-id"] = number(338, 4);
    const char *smem = "/pbam00-resources/smem", *sfpb = "/pbam00-resources/sfpb";
    text(smem, "compatible", "qcom,smem");
    pair(smem, "primary", 0x86300000, 0x100000);
    pair(smem, "auxiliary", 0x60000, 0x8000);
    text(sfpb, "compatible", "qcom,ipc-spinlock-sfpb");
    pair(sfpb, "resource", 0x1905000, 0x8000);
    tree[sfpb]["qcom,num-locks"] = number(8, 4);
    tree[sfpb]["smem-lock-index"] = number(3, 4);
}
static void contains(const std::string &s) { assert(output.find(s) != std::string::npos); }
static void noItems() { assert(output.find("[SMEM] item=") == std::string::npos); }
static void run() {
    output.clear();
    emit_smem_metadata();
    assert(!activeAllocation && ctors == dtors && frees == ctors);
    contains("transport=unverified");
}
static void success() {
    run();
    contains("capture=ok header_bytes=8400 scope=allocator_only");
    const char *expected[] = {
        "item=13 rc=0 region=0 offset=0x4000 bytes=0x800 pa=0x86304000",
        "item=266 rc=0 region=0 offset=0x4800 bytes=0x800 pa=0x86304800",
        "item=18 rc=0 region=0 offset=0x5000 bytes=0x28 pa=0x86305000",
        "item=342 rc=0 region=1 offset=0x1000 bytes=0x800 pa=0x61000"};
    for (const auto *e : expected) contains(e);
    unsigned lines = 0;
    for (size_t p = 0; (p = output.find("[SMEM] item=", p)) != std::string::npos; ++p) ++lines;
    assert(lines == 4);
}
int main(int argc, char **argv) {
    assert(argc == 2);
    fixture();
    const std::string mode = argv[1];
    if (mode.rfind("map_stage_", 0) == 0 || mode.rfind("smd_stage_", 0) == 0) {
        const bool smd = mode.rfind("smd_stage_", 0) == 0;
        mappingStage = std::stoi(mode.substr(10));
        assert(mappingStage < sizeof(mappingNames)/sizeof(mappingNames[0]));
        const unsigned expectedStage = mappingStage;
        mapReturn = 0xe00002be;
        for (unsigned i=0;i<2;++i) {
            output.clear();
            if (smd) emit_smd_metadata(); else emit_smem_metadata();
            const std::string prefix = smd ? "[SMD]" : "[SMEM]";
            contains(prefix + " mapping_rc=0xe00002be stage=" + mappingNames[expectedStage]);
            contains("capture=not_attempted metadata=not_attempted retry=after_reboot");
            contains(prefix + " mapping_pages header=0x86300000+0x3000 lock=0x1908000+0x1000 ram=0xa0100000+0x10000000 scope=geometry_only no_smem_read=1\n");
            assert(output.back()=='\n');
            assert(creates==1 && lockCalls==1 && !captures && !discoveries);
            assert(!activeAllocation && ctors==dtors && frees==i+1);
            mappingStage=(mappingStage+1)%12; // Shared instance preserves first failure.
        }
    } else if (mode.rfind("smd_", 0) == 0) {
        auto runSmd = [] {
            output.clear(); emit_smd_metadata();
            assert(!activeAllocation && ctors == dtors);
            contains("ownership=unproven transport=unverified");
        };
        if (mode == "smd_missing") {
            tree.erase("/pbam00-resources"); runSmd();
            assert(!allocs && !creates && !discoveries);
        } else if (mode == "smd_heap") {
            heapFailure = true; runSmd(); contains("scratch_allocation=failed");
            assert(!creates && !discoveries);
        } else if (mode == "smd_lock") {
            lockFailure = true; runSmd(); contains("metadata=not_attempted");
            contains("stage=local_lock_allocation");
            assert(output.find("mapping_pages")==std::string::npos);
            assert(!creates && !discoveries && frees == 1);
        } else if (mode == "smd_map") {
            mapReturn = kIOReturnNotReady; runSmd(); runSmd();
            contains("metadata=not_attempted");
            assert(creates == 1 && !discoveries && frees == 2);
        } else if (mode == "smd_shared") {
            success(); runSmd();
            contains("metadata=repeatable_observation fifo_access=0 notify=0");
            contains("table=13 slot=6 cid=4 info_item=18 fifo_item=342 word_flags=0 fifo_half=1024");
            contains("direction=tx state=2"); contains("direction=rx state=1");
            contains("inherited_state_not_ownership=1");
            assert(creates == 1 && lockCalls == 1 && captures == 1 && discoveries == 1 && frees == 2);
        } else {
            assert(mode.rfind("smd_result_", 0) == 0);
            runSmd(); contains("table=13");
            discoveryResult = std::stoi(mode.substr(11));
            assert(discoveryResult >= 1 && discoveryResult <= 8);
            runSmd();
            assert(output.find("table=") == std::string::npos);
            assert(output.find("direction=") == std::string::npos);
            assert(creates == 1 && discoveries == 2 && frees == 2);
        }
    } else if (mode == "missing" || mode == "wrong" || mode == "lookup_error" ||
        mode == "null_entry" || mode == "property_error" || mode == "null_property") {
        if (mode == "missing") tree.erase("/pbam00-resources");
        if (mode == "wrong") pair("/pbam00-resources/smem", "primary", 0x86300004, 0x100000);
        if (mode == "lookup_error") dtFailure = 1;
        if (mode == "null_entry") dtFailure = 2;
        if (mode == "property_error") dtFailure = 3;
        if (mode == "null_property") dtFailure = 4;
        run(); contains("resource_contract=missing_or_mismatched"); noItems();
        assert(!allocs && !lockCalls && !creates && !captures);
    } else if (mode == "heap_retry") {
        heapFailure = true; run(); contains("snapshot_allocation=failed"); noItems();
        assert(allocs == 1 && !frees && !lockCalls && !creates && !captures);
        heapFailure = false; success();
        assert(allocs == 2 && frees == 1 && lockCalls == 1 && creates == 1 && captures == 1);
    } else if (mode == "lock_retry") {
        lockFailure = true; run(); contains("local_lock_allocation=failed"); noItems();
        assert(allocs == 1 && frees == 1 && lockCalls == 1 && !creates && !captures);
        lockFailure = false; success();
        assert(allocs == 2 && frees == 2 && lockCalls == 2 && creates == 1 && captures == 1);
    } else if (mode == "map_failure") {
        mapReturn = kIOReturnNotReady;
        for (unsigned i = 0; i < 2; ++i) {
            run(); contains("mapping_rc=0xe00002d8"); contains("retry=after_reboot"); noItems();
            assert(allocs == i + 1 && frees == i + 1 && lockCalls == 1 && creates == 1 && !captures);
        }
    } else if (mode == "success") {
        success(); success();
        assert(allocs == 2 && frees == 2 && lockCalls == 1 && creates == 1 && captures == 2);
    } else if (mode == "missing_items") {
        success(); emptyItems = true; run();
        contains("capture=ok header_bytes=8400");
        for (auto id : {13, 266, 18, 342})
            contains("item=" + std::to_string(id) + " rc=4 region=0 offset=0x0 bytes=0x0 pa=0x0");
        assert(creates == 1 && captures == 2);
    } else if (mode == "resource_removed") {
        success(); tree.erase("/pbam00-resources"); run(); noItems();
        contains("resource_contract=missing_or_mismatched");
        assert(allocs == 1 && frees == 1 && creates == 1 && captures == 1);
    } else {
        assert(mode.rfind("capture_", 0) == 0);
        const int result = std::stoi(mode.substr(8));
        assert(result >= 1 && result <= 6);
        success();
        PbamSmem11Xnu::next = static_cast<PbamSmem11Xnu::Result>(result);
        const char *names[] = {"ok", "not_ready", "local_busy", "remote_busy",
                               "lost_ownership", "faulted", "invalid_header"};
        run(); noItems();
        contains(std::string("capture=") + names[result] + " header_bytes=0");
        assert(creates == 1 && captures == 2 && lockCalls == 1 && allocs == 2 && frees == 2);
    }
    return 0;
}
