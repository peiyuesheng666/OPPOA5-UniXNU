#pragma once
/* One debug boot owns one initially-empty dump zone. Its fixed published
 * extent contains eight independent append-only lines. Never update an old
 * line, the zone size, or any pre-existing persistent record. Caller must
 * validate physical ownership/layout and MMU access before invoking this. */
#if defined(PBAM_SPLASH_MARKER_JOURNAL)
#if !defined(PBAM_DARWIN_JOURNAL) || !defined(PBAM_DISPLAY_JOURNAL) || !defined(PBAM_MDP_CONTEXT_JOURNAL) || !defined(PBAM_MDP_SMMU_JOURNAL)
#error Marker journal requires explicit combined display/context Darwin profile
#endif
#define PBAM_JOURNAL_LINES 50u
#elif defined(PBAM_DISPLAY_JOURNAL) || defined(PBAM_MDP_SMMU_JOURNAL)
#ifndef PBAM_DARWIN_JOURNAL
#error Display journal requires the explicit Darwin diagnostic profile
#endif
#define PBAM_JOURNAL_LINES 24u
#elif defined(PBAM_DARWIN_JOURNAL)
#define PBAM_JOURNAL_LINES 12u
#else
#define PBAM_JOURNAL_LINES 8u
#endif
#define PBAM_JOURNAL_LINE_BYTES 80u
static const char journal_envelope[]="====0.000000-D\nPBAM00-JOURNAL-V2\n";
#define PBAM_JOURNAL_BYTES ((unsigned)(sizeof(journal_envelope)-1)+PBAM_JOURNAL_LINES*PBAM_JOURNAL_LINE_BYTES)
static void journal_order(void) {
#ifdef PBAM_PSTORE_HOST_TEST
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#else
    __asm__ volatile ("dsb sy" ::: "memory");
#endif
}
static int journal_equal(const volatile unsigned char *p,const char *s,unsigned n) {
    for (unsigned i=0;i<n;i++) if (p[i]!=(unsigned char)s[i]) return 0;
    return 1;
}
static int journal_empty_line(const volatile unsigned char *p) {
    for (unsigned i=0;i<PBAM_JOURNAL_LINE_BYTES-1;i++) if (p[i]!=' ') return 0;
    return p[PBAM_JOURNAL_LINE_BYTES-1]=='\n';
}
static inline int journal_create(volatile unsigned *slot,unsigned capacity) {
    if (!slot || ((unsigned long)slot&3) || capacity<12+PBAM_JOURNAL_BYTES ||
        slot[0]!=0x43474244 || slot[1] || slot[2]) return 0;
    volatile unsigned char *out=(volatile unsigned char *)(slot+3);
    unsigned n=0;
    for (;n<sizeof(journal_envelope)-1;n++) out[n]=(unsigned char)journal_envelope[n];
    for (unsigned i=0;i<PBAM_JOURNAL_LINES;i++) {
        for (unsigned j=0;j<PBAM_JOURNAL_LINE_BYTES-1;j++) out[n++]=' ';
        out[n++]='\n';
    }
    journal_order();slot[1]=n;journal_order();slot[2]=n;journal_order();
    return 1;
}
/* Exact reclaimed slot0 only; caller passes region base, never a scan result.
 * Old payload bytes need not be zero after supported pstore unlink. Only a
 * valid signature and zero start/size permit bounded envelope creation. */
static inline int journal_create_reclaimed0(volatile unsigned *base,unsigned zones,unsigned capacity) {
    if (!zones || zones>7) return 0;
    return journal_create(base,capacity);
}
static int journal_append(volatile unsigned *slot,unsigned capacity,
                           const volatile unsigned char *trace) {
    static const char marker[]="PBAM00-UEFI-V2 ";
    static const char hex[]="0123456789abcdef";
    if (!slot || !trace || ((unsigned long)slot&3) || capacity<12+PBAM_JOURNAL_BYTES ||
        slot[0]!=0x43474244 || slot[1]!=PBAM_JOURNAL_BYTES || slot[2]!=PBAM_JOURNAL_BYTES)
        return 0;
    unsigned nonzero=0;
    for (unsigned j=0;j<4;j++) {
        nonzero|=trace[24+j];
        if (trace[28+j]!=(unsigned char)~trace[24+j]) return 0;
    }
    if (!nonzero) return 0;
    volatile unsigned char *out=(volatile unsigned char *)(slot+3);
    if (!journal_equal(out,journal_envelope,sizeof(journal_envelope)-1)) return 0;
    out+=sizeof(journal_envelope)-1;
    for (unsigned i=0;i<PBAM_JOURNAL_LINES;i++,out+=PBAM_JOURNAL_LINE_BYTES) {
        if (journal_empty_line(out)) {
            /* Validate the suffix before changing anything. A torn line or
             * nonblank suffix is evidence to preserve, not free space. */
            for (unsigned j=i+1;j<PBAM_JOURNAL_LINES;j++)
                if (!journal_empty_line(out+(j-i)*PBAM_JOURNAL_LINE_BYTES)) return 0;
            for (unsigned j=0;j<32;j++) {
                unsigned v=trace[j];
                out[sizeof(marker)-1+2*j]=hex[v>>4];
                out[sizeof(marker)+2*j]=hex[v&15];
            }
            journal_order();
            for (unsigned j=0;j<sizeof(marker)-1;j++) out[j]=marker[j];
            journal_order(); /* Prefix publishes the independent line last. */
            return 1;
        }
        if (!journal_equal(out,marker,sizeof(marker)-1) || out[79]!='\n') return 0;
        for (unsigned j=24;j<32;j++) {
            unsigned v=trace[j];
            if (out[sizeof(marker)-1+2*j]!=(unsigned char)hex[v>>4] ||
                out[sizeof(marker)+2*j]!=(unsigned char)hex[v&15]) return 0;
        }
        for (unsigned j=sizeof(marker)-1;j<79;j++)
            if (!((out[j]>='0' && out[j]<='9') || (out[j]>='a' && out[j]<='f'))) return 0;
    }
    return 0;
}
