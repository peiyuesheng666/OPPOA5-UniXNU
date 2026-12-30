// Switch to the stack in the arena checked by BootShim before entry.
#include "BoardLayout.h"
.text
.global _ModuleEntryPoint
_ModuleEntryPoint:
    // Mu DXE uses FP/AdvSIMD. Board shim must reject non-EL1 entry.
    mrs x6, cpacr_el1
    orr x6, x6, #(3 << 20)
    msr cpacr_el1, x6
    isb
    ldr x6, =SEC_TOP
    mov sp, x6
    mov x4, sp
    adr x5, _ModuleEntryPoint
    bl PbamSecMain
1:  wfe  // External recovery guard required before entry.
    b 1b
