#pragma once
// PBAM00 18031 candidate, only after live FDT and owner checks in BootShim.
#define SEC_FV_BASE 0x20000000
#ifdef PBAM_EMBEDDED_XNU
#define SEC_FV_SIZE 0xf00000
#else
#define SEC_FV_SIZE 0xe0000
#endif
#define BOARD_LOG (SEC_FV_BASE + SEC_FV_SIZE)
#define SEC_ARENA_BASE (BOARD_LOG + 0x1000)
#ifdef PBAM_EMBEDDED_XNU
// Offline-only sizing trial for the loader's 256 MiB window and staging buffers.
#define SEC_ARENA_SIZE 0x14000000
#elif defined(PBAM_UEFI_ARENA_64M)
/* Explicit DEBUG layout: enlarge the UEFI SEC/HOB arena to 256 MiB (inside 0x20000000-0x817fffff System RAM). */
#define SEC_ARENA_SIZE 0x10000000
#else
#define SEC_ARENA_SIZE 0x02000000
#endif
#define SEC_TOP (SEC_ARENA_BASE + SEC_ARENA_SIZE)
#define SEC_STACK_SIZE 0x40000
#ifndef __ASSEMBLER__
static inline void BoardStage(unsigned index, unsigned value) {
  volatile unsigned *log = (volatile unsigned *)BOARD_LOG;
  log[index] = value;
  __asm__ volatile ("dc cvac, %0\n dsb sy" :: "r" (&log[index]) : "memory");
}
#endif

#if defined(PBAM_SPLASH_HANDOFF) && (!defined(PBAM_SPLASH_MARKER_JOURNAL) || !defined(PBAM_PSTORE_JOURNAL))
#error Splash handoff requires the explicit debug-only marker journal
#endif
