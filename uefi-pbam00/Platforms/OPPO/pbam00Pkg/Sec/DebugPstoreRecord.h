#pragma once
/* Debug-only, initially-empty persistent RAM zone producer. No geometry or
 * ownership inference here: caller must validate the entire reserved extent.
 * Refuses every occupied slot. No update, erase, compression or allocation. */
static void early_order(void) {
#ifdef PBAM_PSTORE_HOST_TEST
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#else
    __asm__ volatile ("dsb sy" ::: "memory");
#endif
}
static int early_record(volatile unsigned *slot, unsigned capacity,
                        const volatile unsigned char *trace) {
    static const char prefix[]="====0.000000-D\nPBAM00-UEFI-V1 ";
    static const char hex[]="0123456789abcdef";
    const unsigned bytes=(sizeof(prefix)-1)+64+1;
    if (!slot || !trace || ((unsigned long)slot&3) ||
        capacity<12+bytes || slot[0]!=0x43474244 || slot[1] || slot[2]) return 0;
    volatile unsigned char *out=(volatile unsigned char *)(slot+3);
    unsigned n=0;
    for (;n<sizeof(prefix)-1;n++) out[n]=prefix[n];
    for (unsigned i=0;i<32;i++) {
        unsigned v=trace[i]; out[n++]=hex[v>>4]; out[n++]=hex[v&15];
    }
    out[n++]='\n';
    early_order();
    slot[1]=n; early_order();
    slot[2]=n; early_order(); /* Publish size last; no repeated updates. */
    return 1;
}


/* Scan only the validated, bounded dump-zone prefix, never other partitions.
 * Caller supplies <=8 zones of exactly 0x20000 bytes, ECC=0. */
static inline int debug_record_next(volatile unsigned *base, unsigned zones,
                              const volatile unsigned char *trace) {
    if (!base || !zones || zones>8) return 0;
    for (unsigned i=0;i<zones;i++)
        if (early_record(base+i*(0x20000/sizeof(unsigned)),0x20000,trace))
            return 1;
    return 0;
}
