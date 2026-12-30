/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Explicit test-only append to the already validated slot0 descriptor.
 * No timer/guard access, allocation, log erasure or memory ownership change.
 */
#pragma once
#if !defined(PBAM_PHONE_LOADER_DIAGNOSTIC) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG phone diagnostic required
#endif
#include <Library/BaseLib.h>
#include "../../Sec/BoardLayout.h"
#include "../../Sec/DebugJournalDescriptor.h"
#include "../../Sec/DebugPstoreJournal.h"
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

STATIC VOID PhoneLoaderEvent(UINTN Phase,EFI_STATUS Status,UINTN Bytes) {
 volatile unsigned *Log=(volatile unsigned *)(UINTN)BOARD_LOG;
 unsigned long long Slot=0;
 unsigned Record[8];
 if(!journal_descriptor(Log,SEC_FV_BASE,SEC_TOP,&Slot) || !BoardJournalAccessible(Slot)) {
  CpuDeadLoop();return;
 }
 for(UINTN I=0;I<8;I++)Record[I]=Log[I];
 Record[2]=(UINT32)Status;Record[3]=(UINT32)((UINT64)Status>>32);
 Record[4]=(UINT32)Bytes;Record[5]=0xa5c00000u|(UINT32)Phase;
 if(!journal_append((volatile unsigned *)(UINTN)Slot,4096,(CONST volatile unsigned char *)Record))CpuDeadLoop();
}
