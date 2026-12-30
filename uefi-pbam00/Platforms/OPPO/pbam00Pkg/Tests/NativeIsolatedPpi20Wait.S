/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Exact owned IRQ window. No WFI, watchdog, F/A/D mask or timer/GIC writes.
 * Native exception callback masks saved SPSR.I before original ERET.
 */
.text
.align 2
.global PbamIsolatedPpi20Wait
.type PbamIsolatedPpi20Wait,%function
PbamIsolatedPpi20Wait:
 stp x19,x20,[sp,#-16]!
 mov x19,x0
 mov x20,x1
.global PbamIsolatedPpi20WindowStart
PbamIsolatedPpi20WindowStart:
 msr daifclr,#2
 isb
1:
 ldr w2,[x19]
 cbnz w2,2f
 mrs x3,cntvct_el0
 cmp x3,x20
 b.lo 1b
2:
 msr daifset,#2
 isb
.global PbamIsolatedPpi20WindowEnd
PbamIsolatedPpi20WindowEnd:
 ldp x19,x20,[sp],#16
 ret
.size PbamIsolatedPpi20Wait,.-PbamIsolatedPpi20Wait
.section .note.GNU-stack,"",%progbits
