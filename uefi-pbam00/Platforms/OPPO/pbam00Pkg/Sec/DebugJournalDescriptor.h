#pragma once
/* Pure numeric validation of the descriptor published by the validated Shim.
 * This consumes that trusted handoff, not an independently authenticated map.
 * Outputs remain unchanged on rejection. No dereference of the selected RAM. */
static inline int journal_descriptor(const volatile unsigned *log,
        unsigned long long workspace_begin,unsigned long long workspace_end,
        unsigned long long *selected) {
    if (!log || !selected) return 0;
    unsigned long long base=log[10],zones=log[12],slot=log[15];
    unsigned long long dt=log[18],bytes=log[19];
    if (log[14]!=0x41355031 || log[17]!=0x41354a31 ||
        !log[6] || log[7]!=~log[6] || log[11]!=~log[10] ||
        log[13]!=~log[12] || log[16]!=~log[15] ||
        log[20]!=~log[18] || log[21]!=~log[19] ||
        !base || (base&4095) || !zones || zones>7 ||
        base+0x100000>0x100000000ULL ||
        slot<base || slot+0x20000>base+zones*0x20000 ||
        ((slot-base)&0x1ffff) || !dt || (dt&7) || bytes<40 || bytes>0x200000 ||
        dt+bytes>0x100000000ULL || workspace_begin>=workspace_end ||
        !(workspace_end<=base || workspace_begin>=base+0x100000) ||
        !(dt+bytes<=base || dt>=base+0x100000)) return 0;
#ifdef PBAM_RECLAIM_SLOT0
    if (slot!=base) return 0;
#endif
    *selected=slot;return 1;
}
