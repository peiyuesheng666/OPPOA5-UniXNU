// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stddef.h>
#include <stdint.h>
#if !defined(PBAM_ADRENO_FILE_HOST_TEST)
#include <IOKit/IOLib.h>
#include <libkern/crypto/sha2.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/uio.h>
#include <sys/vnode.h>
#endif

// Sleepable, CPU-only input loader. Fixed paths and SHA256 pins identify our
// local firmware inventory; they do NOT replace authenticated PAS13 ZAP loading.
// NOFOLLOW here applies to the final component on XNU 8792, not every parent.
class PbamAdrenoFirmwareFile {
public:
    enum class Kind { Pm4, Pfp };
    PbamAdrenoFirmwareFile() = default;
    ~PbamAdrenoFirmwareFile() { release(); }
    PbamAdrenoFirmwareFile(const PbamAdrenoFirmwareFile &) = delete;
    PbamAdrenoFirmwareFile &operator=(const PbamAdrenoFirmwareFile &) = delete;

    int load(Kind kind) {
        if (memory_) return EBUSY;
        if (kind != Kind::Pm4 && kind != Kind::Pfp) return EINVAL;
        const size_t bytes = expectedSize(kind);
        const char *path = fixedPath(kind);
        vfs_context_t ctx = vfs_context_kernel();
        vnode_t vp = nullptr;
        int error = vnode_open(path, FREAD | O_NONBLOCK, 0,
                               VNODE_LOOKUP_NOFOLLOW, &vp, ctx);
        if (error) return error;
        struct vnode_attr va;
        VATTR_INIT(&va);
        VATTR_WANTED(&va, va_uid);
        VATTR_WANTED(&va, va_mode);
        VATTR_WANTED(&va, va_nlink);
        VATTR_WANTED(&va, va_data_size);
        error = vnode_getattr(vp, &va, ctx);
        if (!error && (vnode_vtype(vp) != VREG ||
            !VATTR_IS_SUPPORTED(&va, va_uid) || !VATTR_IS_SUPPORTED(&va, va_mode) ||
            !VATTR_IS_SUPPORTED(&va, va_nlink) || !VATTR_IS_SUPPORTED(&va, va_data_size) ||
            va.va_uid != 0u || (va.va_mode & 07777u) != 0600u ||
            va.va_nlink != 1u || va.va_data_size != bytes)) error = EAUTH;
        if (!error) {
            memory_ = IOMalloc(bytes);
            if (!memory_) error = ENOMEM;
            else {
                bytes_ = bytes;
                int residual = 0;
                error = vn_rdwr(UIO_READ, vp, static_cast<char *>(memory_),
                    static_cast<int>(bytes), 0, UIO_SYSSPACE, 0,
                    vfs_context_ucred(ctx), &residual, vfs_context_proc(ctx));
                if (!error && residual) error = EIO;
                if (!error) {
                    error = verify(kind, memory_, bytes);
                }
            }
        }
        const int closeError = vnode_close(vp, FREAD, ctx);
        if (!error) error = closeError;
        if (error) release();
        return error;
    }
    static size_t expectedSize(Kind kind) {
        return kind == Kind::Pm4 ? 19572u : kind == Kind::Pfp ? 16144u : 0u;
    }
    // Direct children of XNU's mounted Data; no Recovery/fallback assumptions.
    static const char *fixedPath(Kind kind) {
        return kind == Kind::Pm4 ? "/private/var/pbam-adreno-pm4.fw" :
               kind == Kind::Pfp ? "/private/var/pbam-adreno-pfp.fw" : nullptr;
    }
    static int verify(Kind kind, const void *data, size_t bytes) {
        if (!expectedSize(kind) || !data || bytes != expectedSize(kind)) return EINVAL;
        const char *pin = kind == Kind::Pm4 ?
            "6419f35956ec7307af83723fedfba752520bacd8389eda0d0120e185e4cb1d3f" :
            "7ab3cd917e1f875f6a8387f8bc5efcf11ce9c88542ef2fc3cbda7d4b7b163286";
        SHA256_CTX hash;
        uint8_t digest[SHA256_DIGEST_LENGTH];
        SHA256_Init(&hash);
        SHA256_Update(&hash, data, bytes);
        SHA256_Final(digest, &hash);
        static const char hex[] = "0123456789abcdef";
        for (size_t i = 0; i < sizeof(digest); ++i) {
            if (hex[digest[i] >> 4] != pin[i * 2] ||
                hex[digest[i] & 15u] != pin[i * 2 + 1]) return EAUTH;
        }
        return 0;
    }
    const void *data() const { return memory_; }
    size_t size() const { return bytes_; }
private:
    void *memory_ = nullptr;
    size_t bytes_ = 0;
    void release() {
        if (memory_) IOFree(memory_, bytes_);
        memory_ = nullptr;
        bytes_ = 0;
    }
};
