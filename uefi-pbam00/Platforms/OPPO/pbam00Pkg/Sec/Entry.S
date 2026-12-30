// Switch to the stack in the arena checked by BootShim before entry.
#include "QemuLayout.h"
.text
.global _ModuleEntryPoint
_ModuleEntryPoint:
    // Mu DXE uses FP/AdvSIMD. QEMU Linux entry runs at EL1.
    mrs x6, cpacr_el1
    orr x6, x6, #(3 << 20)
    msr cpacr_el1, x6
    isb
    ldr x6, =SEC_TOP
    mov sp, x6
    mov x4, sp
    adr x5, _ModuleEntryPoint
    bl PbamSecMain
    mov x6, #0x09000000    // QEMU virt PL011 only
1:  ldrb w7, [x0], #1
    cbz w7, 2f
    str w7, [x6]
    b 1b
2:  mov w0, #0x84000000
    add w0, w0, #8
    hvc #0
3:  wfe
    b 3b
