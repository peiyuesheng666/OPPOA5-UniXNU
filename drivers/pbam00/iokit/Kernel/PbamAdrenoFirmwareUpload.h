// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "PbamAdrenoFirmwareFile.h"

// Explicit, bounded ordinary-microcode transfer on the sole USB kernel thread.
// This is running protocol state, not a RAM-disk file or a boot-time action.
// It never accepts a path, ZAP image, MMIO address or partition operation.
class PbamAdrenoFirmwareUpload {
public:
    using File = PbamAdrenoFirmwareFile;
    using Kind = File::Kind;
    PbamAdrenoFirmwareUpload() = default;
    ~PbamAdrenoFirmwareUpload() { abort(); }
    PbamAdrenoFirmwareUpload(const PbamAdrenoFirmwareUpload &) = delete;
    PbamAdrenoFirmwareUpload &operator=(const PbamAdrenoFirmwareUpload &) = delete;

    int begin(Kind kind) {
        if (data_) return EBUSY;
        const size_t bytes = File::expectedSize(kind);
        if (!bytes) return EINVAL;
        data_ = static_cast<uint8_t *>(IOMalloc(bytes));
        if (!data_) return ENOMEM;
        kind_ = kind;
        return 0;
    }
    int append(uint32_t offset, const char *hex) {
        if (!data_ || !hex || offset != received_) return EINVAL;
        uint8_t decoded[32];
        size_t chars = 0;
        while (chars < sizeof(decoded) * 2 + 1 && hex[chars]) ++chars;
        if (!chars || chars > sizeof(decoded) * 2 || (chars & 1)) return EINVAL;
        const size_t bytes = chars / 2;
        if (bytes > File::expectedSize(kind_) - received_) return EFBIG;
        for (size_t i = 0; i < chars; i += 2) {
            const int hi = nibble(hex[i]), lo = nibble(hex[i + 1]);
            if (hi < 0 || lo < 0) return EINVAL;
            decoded[i / 2] = static_cast<uint8_t>((hi << 4) | lo);
        }
        // Validate the whole chunk before changing transfer state.
        for (size_t i = 0; i < bytes; ++i) data_[received_ + i] = decoded[i];
        received_ += bytes;
        return 0;
    }
    int commit() {
        if (!data_ || received_ != File::expectedSize(kind_)) return EINVAL;
        int error = File::verify(kind_, data_, received_);
        if (error) return error;  // No filesystem writes before the pin matches.
        vfs_context_t ctx = vfs_context_kernel();
        vnode_t vp = nullptr;
        // Never truncate on open. Only these two fixed Data files are writable.
        error = vnode_open(File::fixedPath(kind_), FWRITE | O_CREAT | O_NONBLOCK,
                           0600, VNODE_LOOKUP_NOFOLLOW, &vp, ctx);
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
            va.va_nlink != 1u || va.va_data_size > received_)) error = EAUTH;
        if (!error) {
            int residual = 0;
            error = vn_rdwr(UIO_WRITE, vp, reinterpret_cast<char *>(data_),
                static_cast<int>(received_), 0, UIO_SYSSPACE, IO_UNIT | IO_SYNC,
                vfs_context_ucred(ctx), &residual, vfs_context_proc(ctx));
            if (!error && residual) error = EIO;
        }
        const int closeError = vnode_close(vp, FWRITE, ctx);
        if (!error) error = closeError;
        // No readback: report write/close status only. Failure may leave a
        // partial file; retained verified input permits an explicit retry.
        if (!error) abort();
        return error;
    }
    void abort() {
        if (data_) IOFree(data_, File::expectedSize(kind_));
        data_ = nullptr;
        received_ = 0;
    }
    bool active() const { return data_ != nullptr; }
    size_t received() const { return received_; }
    size_t expected() const { return active() ? File::expectedSize(kind_) : 0u; }
private:
    uint8_t *data_ = nullptr;
    size_t received_ = 0;
    Kind kind_ = Kind::Pm4;
    static int nibble(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }
};
