// SPDX-License-Identifier: BSD-2-Clause-Patent
// DEBUG carrier-only phase boundary; no RAM grant or inherited CPU/DMA proof.
// No return to the old PbamSecMain frame after entry. Clears only the already
// reserved SEC stack, not source Image/Shim, FDT, HOBs or arbitrary RAM.
#if !defined(PBAM_CARRIER_FRESH_DXE_STACK) || !defined(PBAM_SEC_RETIRE_ENTRY) || !defined(PBAM_CARRIER_SPARSE_ENTRY) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG retired-entry sparse-carrier fresh-DXE-stack profile required
#endif
#include "BoardLayout.h"
.text
.balign 4
.global PbamEnterDxeWithFreshStack
.type PbamEnterDxeWithFreshStack,%function
PbamEnterDxeWithFreshStack:
    // These checks have no stack/memory access and never alter the guard.
    mrs x6, CurrentEL
    cmp x6, #4
    b.ne .Lrefuse
    mrs x6, SPSel
    cbz x6, .Lrefuse
    mrs x6, daif
    cmp x6, #0x3c0
    b.ne .Lrefuse
    mrs x6, sctlr_el1
    tbz x6, #0, .Lrefuse
    tbz x6, #2, .Lrefuse
    mrs x6, cpacr_el1
    ubfx x6, x6, #20, #2
    cmp x6, #3
    b.ne .Lrefuse
    // Inherited exception vector must already be the owned FV fail-stop table.
    mrs x6, vbar_el1
    tst x6, #0x7ff
    b.ne .Lrefuse
    ldr x7, =SEC_FV_BASE
    cmp x6, x7
    b.lo .Lrefuse
    ldr x7, =(SEC_FV_BASE + SEC_FV_SIZE - 0x800)
    cmp x6, x7
    b.hi .Lrefuse
    mov x6, sp
    ldr x7, =(SEC_TOP - SEC_STACK_SIZE)
    cmp x6, x7
    b.lo .Lrefuse
    ldr x7, =SEC_TOP
    cmp x6, x7
    b.hs .Lrefuse
    tst x6, #15
    b.ne .Lrefuse
    // Point SP above the entire reserved stack before erasing any old frame.
    // DAIF remains masked; early FV vectors do not use this stack or ERET.
    mov sp, x7
    ldr x6, =(SEC_TOP - SEC_STACK_SIZE)
.global PbamFreshDxeStackErase
PbamFreshDxeStackErase:
.Lerase:
    stp xzr, xzr, [x6], #16
    cmp x6, x7
    b.lo .Lerase
    dsb sy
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
    mov x0, xzr
    mov x1, xzr
    mov x2, xzr
    mov x3, xzr
    mov x4, xzr
    mov x5, xzr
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
    // The original Mu loader takes exactly (NULL, 0). HOB list remains at
    // its existing separately-owned backing; no old C frame is needed.
.global PbamFreshDxeStackReady
PbamFreshDxeStackReady:
#ifdef PBAM_CARRIER_FRESH_CONTEXT
    // No old-stack inputs. Reconstruct bounded run/HOB context on fresh stack.
    bl PbamContinueCarrierFromFreshStack
#else
    bl LoadDxeCoreFromFv
#endif
.global PbamFreshDxeReturned
PbamFreshDxeReturned:
    wfe
    b PbamFreshDxeReturned
.global PbamFreshDxeRefuse
PbamFreshDxeRefuse:
.Lrefuse:
    wfe
    b PbamFreshDxeRefuse
.size PbamEnterDxeWithFreshStack, .-PbamEnterDxeWithFreshStack
.ltorg
