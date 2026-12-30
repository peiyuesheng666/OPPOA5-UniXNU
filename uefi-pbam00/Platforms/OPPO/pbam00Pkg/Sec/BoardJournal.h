#pragma once
#ifdef PBAM_PSTORE_JOURNAL
#include "BoardLayout.h"
#include "DebugJournalDescriptor.h"
#include "DebugPstoreJournal.h"
#ifdef PBAM_NATIVE_SCANOUT32
#include "ArchPhaseTiming.h"
#ifdef PBAM_SHIM_SPAN_TIMING
#include "ShimSpanTiming.h"
#endif
#endif
/* Do not touch the physical zone after MMU enable unless translation proves
 * writable identity mapping with Device-nGnRnE attributes (MAIR value zero).
 * Only the first page is used; journal producer capacity is limited to it. */
static inline int BoardJournalAccessible(unsigned long long slot) {
    unsigned long long el,control,par;
    __asm__ volatile ("mrs %0, CurrentEL" : "=r"(el));
    if (el!=4) return 0;
    __asm__ volatile ("mrs %0, sctlr_el1" : "=r"(control));
    if (!(control&1)) return !(control&4);
    __asm__ volatile ("at s1e1w, %1\n isb\n mrs %0, par_el1"
                      : "=r"(par) : "r"(slot) : "memory");
    return !(par&1) && (par&0x0000fffffffff000ULL)==slot && !(par>>56);
}
__attribute__((noinline)) static void BoardJournalEmit(void) {
    volatile unsigned *log=(volatile unsigned *)(unsigned long)BOARD_LOG;
    unsigned long long slot=0;
    if (journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&slot) && BoardJournalAccessible(slot)) {
#ifdef PBAM_NATIVE_SCANOUT32
        unsigned phase=PbamTimingPhase(log);
        if (phase) {
            unsigned private_record[8];
            for (unsigned i=0;i<8;i++) private_record[i]=log[i];
            /* Failure leaves the ordinary diagnostic payload, not invented time.
             * The explicit timing consumer will refuse a missing timing tag. */
#ifdef PBAM_SHIM_SPAN_TIMING
            int timed=PbamTimingSample(private_record,phase);
            if (timed && (phase==1 || phase==2))
                (void)PbamShimSpanTimingObserve(private_record,phase);
#else
            (void)PbamTimingSample(private_record,phase);
#endif
            (void)journal_append((volatile unsigned *)(unsigned long)slot,4096,
                                 (const volatile unsigned char *)private_record);
            return;
        }
#endif
        (void)journal_append((volatile unsigned *)(unsigned long)slot,4096,
                             (const volatile unsigned char *)log);
    }
}
#endif
