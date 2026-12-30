#ifdef PBAM_FV
#include "Fv.h"
#include "QemuLayout.h"
#if FD_BASE != SEC_FV_BASE || !defined(QEMU_TEST)
#error QEMU SEC layout mismatch
#endif
#endif
#include <libfdt.h>
#include "Handoff.h"
#ifndef FD_BASE
#error Require an explicit target, never guess a firmware location
#endif
extern unsigned char _start[],stack_top[],payload_start[],payload_end[];
#ifdef QEMU_TEST
static void result(unsigned code) {
    volatile unsigned *uart=(void *)0x09000000;
    *uart='S'; *uart='0'+code; *uart='\n';
}
#else
static void result(unsigned code) { (void)code; }
#endif
Phys prepare(const void *dt) {
    Span loader={(Phys)_start,(Phys)stack_top};
    Phys size=(Phys)payload_end-(Phys)payload_start;
    Phys addr=(Phys)dt;
    /* Linux arm64 boot protocol limits the flattened tree to 2 MiB. */
    if (!addr || (addr&7) || addr>0xffffffffULL-sizeof(struct fdt_header) ||
        fdt_magic(dt)!=FDT_MAGIC || fdt_totalsize(dt)>0x200000 ||
        addr+fdt_totalsize(dt)>0x100000000ULL) {
        result(PBAM_FDT); return 0;
    }
    Phys footprint=size;
#ifdef PBAM_FV
    if (size!=SEC_FV_SIZE) { result(PBAM_BAD_FV); return 0; }
    footprint+=SEC_ARENA_SIZE;
#endif
    int status=PbamCheckHandoff(dt,fdt_totalsize(dt),addr,&loader,1,FD_BASE,footprint);
#ifdef PBAM_FV
    if (status==PBAM_OK && !fv_valid(payload_start,size)) status=PBAM_BAD_FV;
#endif
    // Only QEMU: before using the arena as tested RAM, verify every word
    // with an address pattern and clear it before the SEC stack switch.
#ifdef PBAM_FV
    if (status==PBAM_OK) {
        volatile Phys *ram=(volatile Phys *)(Phys)SEC_ARENA_BASE;
        Phys words=SEC_ARENA_SIZE/sizeof(Phys);
        for (Phys i=0;i<words;i++) ram[i]=~(Phys)&ram[i];
        for (Phys i=0;i<words;i++) {
            if (ram[i]!=~(Phys)&ram[i]) { status=PBAM_RAM_TEST; break; }
            ram[i]=0;
        }
    }
#endif
    result(status);
    if (status!=PBAM_OK) return 0;
    unsigned char *dst=(void *)(Phys)FD_BASE;
    for (Phys i=0;i<size;i++) dst[i]=payload_start[i];
    return FD_BASE;
}
