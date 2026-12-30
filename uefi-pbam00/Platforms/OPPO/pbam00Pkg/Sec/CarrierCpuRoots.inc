// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included ONLY by disposable explicit DEBUG fresh-context staging.
// Primary EL1 roots only. No AP, DMA, secure/EL2/EL3 or source-ownership grant.
#if !defined(PBAM_CARRIER_CPU_ROOTS) || !defined(PBAM_CARRIER_FRESH_CONTEXT) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG fresh-context CPU-root retirement profile required
#endif
.global PbamCarrierCpuRootsBegin
PbamCarrierCpuRootsBegin:
    // Existing outer assembly has accepted EL1h, DAIF and owned current SP.
    mrs x6, mpidr_el1
    ldr x7, =0xff00ffffff
    tst x6, x7
    b.ne PbamFreshDxeRefuse
    // Mu PrePi HOB pointer is TPIDR_EL0. NEVER clear this live root.
    mrs x6, tpidr_el0
    ldr x7, =SEC_ARENA_BASE
    cmp x6, x7
    b.ne PbamFreshDxeRefuse
    mrs x6, ttbr0_el1
    tst x6, #0xfff
    b.ne PbamFreshDxeRefuse
    cmp x6, x7
    b.lo PbamFreshDxeRefuse
    ldr x7, =(SEC_TOP - SEC_STACK_SIZE)
    cmp x6, x7
    b.hs PbamFreshDxeRefuse
    mrs x6, ttbr1_el1
    cbnz x6, PbamFreshDxeRefuse
    // Exact original owned fail-stop vector, not just any aligned FV address.
    adr x7, PbamSecVectorStorage
    add x7, x7, #0x7ff
    and x7, x7, #0xfffffffffffff800
    mrs x6, vbar_el1
    cmp x6, x7
    b.ne PbamFreshDxeRefuse
    // No code in this bounded SEC path uses these dormant inherited roots.
    // SP_EL1 is the selected active stack; zero SP_EL0 fails closed on misuse.
    // The only exception path is owned fail-stop, never inherited ERET.
    msr sp_el0, xzr
    msr tpidrro_el0, xzr
    msr tpidr_el1, xzr
    adr x6, PbamFreshDxeRefuse
    msr elr_el1, x6
    mov x7, #0x3c5
    msr spsr_el1, x7
    isb
    // Readback of CPU controls, NOT storage/image/pixel readback.
    mrs x7, sp_el0
    cbnz x7, PbamFreshDxeRefuse
    mrs x7, tpidrro_el0
    cbnz x7, PbamFreshDxeRefuse
    mrs x7, tpidr_el1
    cbnz x7, PbamFreshDxeRefuse
    mrs x7, elr_el1
    cmp x7, x6
    b.ne PbamFreshDxeRefuse
    mrs x6, spsr_el1
    cmp x6, #0x3c5
    b.ne PbamFreshDxeRefuse
    // Restore the outer stack-erasure bound clobbered by checks above.
    ldr x7, =SEC_TOP
.global PbamCarrierCpuRootsReady
PbamCarrierCpuRootsReady:
