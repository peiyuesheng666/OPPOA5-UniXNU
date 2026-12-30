// AArch64 Linux Image entry. X0 = FDT, MMU/data cache off, primary CPU only.
.section .head,"ax"
.global _start
_start:
    b shim_start
    nop
    .quad 0x80000
    .quad image_bytes
    .quad 0xa
    .quad 0,0,0
    .ascii "ARM\x64"
    .long 0
shim_start:
    msr daifset, #15
    // No stores before checking execution state and excluding x0 from
    // the Image + NOLOAD stack. The caller must provide readable DT memory.
    mrs x2, CurrentEL
    cmp x2, #4
#ifdef PBAM_BOARD_ENTRY
    // Board SEC uses EL1-only CPACR/MMU operations. Reject other ELs
    // before any FDT read, stack store, PMIC transaction or guard setup.
    // Do not silently change EL or firmware/security configuration.
    b.ne early_reject
    mrs x2, sctlr_el1
#else
    // The generic/QEMU shim also supports an EL2-specific payload.
    b.eq 1f
    cmp x2, #8
    b.ne early_reject
    mrs x2, sctlr_el2
    b 2f
1:  mrs x2, sctlr_el1
#endif
2:  tbnz x2, #0, early_reject
    tbnz x2, #2, early_reject
    cbz x0, early_reject
    tst x0, #7
    b.ne early_reject
    add x2, x0, #39
    lsr x3, x2, #32
    cbnz x3, early_reject
    cmp x2, x0
    b.lo early_reject
    ldr w2, [x0, #4]
    rev w2, w2
    cmp w2, #40
    b.lo early_reject
    cmp w2, #0x200, lsl #12
    b.hi early_reject
    add x2, x0, x2
    lsr x3, x2, #32
    cbnz x3, early_reject
#ifdef PBAM_EMBEDDED_XNU
    // A 15 MiB FV exceeds ADR range. ADRP needs a page-aligned load base.
    adr x3, _start
    tst x3, #0xfff
    b.ne early_reject
    adrp x1, stack_top
    add x1, x1, :lo12:stack_top
#else
    adr x1, stack_top
#endif
    cmp x0, x1
    b.hs 3f
    adr x3, _start
    cmp x2, x3
    b.hi early_reject
3:
    mov sp, x1
    mov x19, x0
    bl prepare
    cbz x0, failed
    mov x5, x0
    mov x0, x19
    mov x1, xzr
    mov x2, xzr
    mov x3, xzr
    dsb sy
    ic iallu
    dsb sy
    isb
    br x5
failed:
#ifdef QEMU_TEST
    mov w0,#0x84000000
    add w0,w0,#8
    hvc #0
#endif
    wfe
    b failed

early_reject:
#ifdef QEMU_TEST
    mov x6, #0x09000000
    mov w7, #'E'
    str w7, [x6]
#endif
    b failed
