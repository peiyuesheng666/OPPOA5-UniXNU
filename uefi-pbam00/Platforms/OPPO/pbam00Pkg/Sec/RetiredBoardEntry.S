// SPDX-License-Identifier: BSD-2-Clause-Patent
// Explicit DEBUG-only alternative. Original BoardEntry.S/defaults stay unchanged.
#if !defined(PBAM_SEC_RETIRE_ENTRY) || !defined(PBAM_GUARD_EPOCH) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG guard-epoch retired-SEC-entry profile required
#endif
#include "BoardLayout.h"
.text
.global _ModuleEntryPoint
_ModuleEntryPoint:
    // No stack or memory access before accepting the inherited execution state.
    mrs x6, CurrentEL
    cmp x6, #4
    b.ne PbamSecEntryReject
    mrs x6, SPSel
    cbz x6, PbamSecEntryReject
    mrs x6, daif
    cmp x6, #0x3c0
    b.ne PbamSecEntryReject
    mrs x6, sctlr_el1
    tbnz x6, #0, .Lentry_reject
    tbnz x6, #2, .Lentry_reject

    // GenFv may relocate the PE base by 512 bytes. Select an aligned 2KiB
    // subwindow of a 4KiB owned branch table instead of assuming ELF alignment
    // implies physical VBAR alignment. Every 128-byte slot is identical in role.
    adr x6, PbamSecVectorStorage
    add x6, x6, #0x7ff
    and x6, x6, #0xfffffffffffff800
    msr vbar_el1, x6
    isb

    // Original FP enable behavior, then retire inherited SIMD register contents.
    mrs x6, cpacr_el1
    orr x6, x6, #(3 << 20)
    msr cpacr_el1, x6
    isb
    movi v0.16b, #0
    movi v1.16b, #0
    movi v2.16b, #0
    movi v3.16b, #0
    movi v4.16b, #0
    movi v5.16b, #0
    movi v6.16b, #0
    movi v7.16b, #0
    movi v8.16b, #0
    movi v9.16b, #0
    movi v10.16b, #0
    movi v11.16b, #0
    movi v12.16b, #0
    movi v13.16b, #0
    movi v14.16b, #0
    movi v15.16b, #0
    movi v16.16b, #0
    movi v17.16b, #0
    movi v18.16b, #0
    movi v19.16b, #0
    movi v20.16b, #0
    movi v21.16b, #0
    movi v22.16b, #0
    movi v23.16b, #0
    movi v24.16b, #0
    movi v25.16b, #0
    movi v26.16b, #0
    movi v27.16b, #0
    movi v28.16b, #0
    movi v29.16b, #0
    movi v30.16b, #0
    movi v31.16b, #0
    msr fpcr, xzr
    msr fpsr, xzr
    ldr x6, =SEC_TOP
    mov sp, x6
    // x0 remains the live input FDT; x4/x5 are the existing SEC C ABI.
    mov x4, sp
    adr x5, _ModuleEntryPoint
    mov x1, xzr
    mov x2, xzr
    mov x3, xzr
    mov x6, xzr
    mov x7, xzr
    mov x8, xzr
    mov x9, xzr
    mov x10, xzr
    mov x11, xzr
    mov x12, xzr
    mov x13, xzr
    mov x14, xzr
    mov x15, xzr
    mov x16, xzr
    mov x17, xzr
    mov x18, xzr
    mov x19, xzr
    mov x20, xzr
    mov x21, xzr
    mov x22, xzr
    mov x23, xzr
    mov x24, xzr
    mov x25, xzr
    mov x26, xzr
    mov x27, xzr
    mov x28, xzr
    mov x29, xzr
    mov x30, xzr
    bl PbamSecMain
.global PbamSecEntryReturned
PbamSecEntryReturned:
    wfe
    b PbamSecEntryReturned
.global PbamSecEntryReject
PbamSecEntryReject:
.Lentry_reject:
    wfe
    b PbamSecEntryReject
.global PbamSecEntryFault
PbamSecEntryFault:
    // No writes, calls, exception return or guard programming. The existing
    // independent reset deadline remains the only recovery mechanism here.
    wfe
    b PbamSecEntryFault
    .ltorg
    .balign 128
.global PbamSecVectorStorage
PbamSecVectorStorage:
    .rept 32
    b PbamSecEntryFault
    .space 124, 0
    .endr
.global PbamSecVectorStorageEnd
PbamSecVectorStorageEnd:
