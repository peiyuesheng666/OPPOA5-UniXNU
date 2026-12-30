// SPDX-License-Identifier: BSD-2-Clause-Patent
// Explicit DEBUG diagnostic BRK only. Mu saves context and executes ERET.
#include <AsmMacroLib.h>
ASM_FUNC(FoundationTrap)
 stp x18,x30,[sp,#-16]!
 mov x0,#0x5678
 movk x0,#0x1234,lsl #16
 mov x18,#0x3210
 movk x18,#0x7654,lsl #16
 .globl FoundationBrkSite
FoundationBrkSite:
 brk #0xa510
 .globl FoundationAfterBrk
FoundationAfterBrk:
 mov x1,#0x5678
 movk x1,#0x1234,lsl #16
 cmp x0,x1
 cset x2,ne
 mov x1,#0x3210
 movk x1,#0x7654,lsl #16
 cmp x18,x1
 cset x3,ne
 orr x0,x2,x3
 ldp x18,x30,[sp],#16
 ret
