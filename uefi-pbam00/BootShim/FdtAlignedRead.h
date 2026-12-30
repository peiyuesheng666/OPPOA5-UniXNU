#pragma once
/* Optional native DEBUG shim build overlay; upstream libfdt sources unchanged.
 * The ordinary byte-safe accessor is retained for unaligned addresses. On a
 * naturally aligned address a single native word reads EXACTLY the same four
 * bytes, never adjacent memory. No FDT_ASSUME_MASK, validation cache, skipped
 * check, CPU state/cache/MMIO change or mutation of the tree is introduced.
 * Only the original accessor's byte representation is replaced. */
#ifndef __ASSEMBLER__
#include <libfdt.h>
#if defined(PBAM_NATIVE_SCANOUT32) && defined(PBAM_FDT_ALIGNED_READS)
typedef uint32_t PbamFdtReadWord __attribute__((__may_alias__));
__attribute__((always_inline)) static inline uint32_t PbamFdtAligned32(const fdt32_t *p) {
    if (!((uintptr_t)p&3u)) {
        uint32_t word=*(const volatile PbamFdtReadWord *)(const void *)p;
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
        return __builtin_bswap32(word);
#elif __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
        return word;
#else
#error Unsupported byte order
#endif
    }
    return fdt32_ld(p);
}
/* libfdt's header field accessors are macros, expanded at the actual call.
 * This override follows the header inclusion, leaving the fallback definition
 * intact. Internal fdt32_ld_ already performs aligned structural loads. */
#define fdt32_ld(p) PbamFdtAligned32(p)
#endif

#endif /* !__ASSEMBLER__ */
