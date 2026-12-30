"""Exact opt-in patch of the real phone timer's read-only HOB bounds check.

No QEMU topology, timer/MMIO/IRQ operations or guard changes. The parser still
bounds every table in the original arena, accepts only the original arena plus
one exact tested/held current-boot RAM handoff, and retains FDT allocation checks.
"""
def patch(source):
    anchor='#include "Ppi20TimerNative.h"'
    assert source.count(anchor)==1
    source=source.replace(anchor,anchor+'\n#include "PhoneBootRamHandoff.h"\n'
        '#if !defined(PBAM_PHONE_BOOT_RAM_EXPERIMENT)\n#error Explicit phone RAM experiment required\n#endif')
    anchor=' unsigned ram=0,fdt=0;UINTN copy=0;'
    assert source.count(anchor)==1
    source=source.replace(anchor,
        ' PbamPhoneRamHandoff ram_handoff;\n'
        ' if(EFI_ERROR(PbamInspectPhoneRamHandoff(hit,&ram_handoff)) ||\n'
        '    EFI_ERROR(PbamPhoneRamHandoffReady(&ram_handoff)))return FALSE;\n'
        ' unsigned ram=0,extra_ram=0,fdt=0;UINTN copy=0;')
    anchor="""    if(++ram!=1 || r->PhysicalStart!=SEC_ARENA_BASE || r->ResourceLength!=SEC_ARENA_SIZE ||
       (r->ResourceAttribute&required)!=required)return FALSE;"""
    assert source.count(anchor)==1
    source=source.replace(anchor,
        '    if(r->PhysicalStart==SEC_ARENA_BASE){\n'
        '     if(++ram!=1 || r->ResourceLength!=SEC_ARENA_SIZE ||\n'
        '        (r->ResourceAttribute&required)!=required)return FALSE;\n'
        '    }else{\n'
        '     if(++extra_ram!=1 || r->PhysicalStart!=ram_handoff.Run.base ||\n'
        '        r->ResourceLength!=ram_handoff.Run.end-ram_handoff.Run.base ||\n'
        '        r->ResourceAttribute!=required)return FALSE;\n'
        '    }')
    anchor=' if(ram!=1 || fdt!=1 || (copy&4095)'
    assert source.count(anchor)==1
    source=source.replace(anchor,' if(ram!=1 || extra_ram!=1 || fdt!=1 || copy!=ram_handoff.Fdt || (copy&4095)')
    anchor=' if(p[0]!=0xedfe0dd0 || n<40 || n>PBAM_GIC_FDT_MAX_BYTES ||'
    assert source.count(anchor)==1
    source=source.replace(anchor,' if(p[0]!=0xedfe0dd0 || n!=ram_handoff.FdtBytes || n<40 || n>PBAM_GIC_FDT_MAX_BYTES ||')
    anchor=' *dt=(CONST VOID *)copy;*bytes=n;*top=copy;return TRUE;'
    assert source.count(anchor)==1
    source=source.replace(anchor,' if(EFI_ERROR(PbamPhoneRamHandoffReady(&ram_handoff)))return FALSE;\n'+anchor)
    return source
