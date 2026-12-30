#include <PiPei.h>
#include <Library/ArmLib.h>
#include <Library/ArmMmuLib.h>
#include "BoardLayout.h"
#ifdef PBAM_SPLASH_HANDOFF
#if !defined(PBAM_SPLASH_MARKER_JOURNAL) || !defined(PBAM_PSTORE_JOURNAL)
#error Splash mapping is only for the explicit fresh guarded marker handoff profile
#endif
#include <Library/BaseLib.h>
#include "SplashHandoff.h"
#endif
#ifdef PBAM_PSTORE_JOURNAL
#include "DebugJournalDescriptor.h"
#endif

// AT probes translations without dereferencing untrusted or unmapped memory.
STATIC UINT64 Translate (UINTN Va, BOOLEAN Write) {
  UINT64 Par;
  if (Write) {
    __asm__ volatile ("at s1e1w, %0" :: "r" (Va) : "memory");
  } else {
    __asm__ volatile ("at s1e1r, %0" :: "r" (Va) : "memory");
  }
  __asm__ volatile ("isb\n mrs %0, par_el1" : "=r" (Par) :: "memory");
  return Par;
}

STATIC BOOLEAN Identity (UINTN Page, BOOLEAN Writable) {
  UINT64 R = Translate (Page, FALSE);
  UINT64 W = Translate (Page, TRUE);
  return !(R & 1) && (R & 0x0000fffffffff000ULL) == Page &&
         (Writable ? !(W & 1) : (W & 1));
}

// Only call after the DT copy and PHIT are complete. No mapping of the
// original shim, DT, or all of /memory. No peripheral mappings.
BOOLEAN PbamEnableMmu (UINTN Copy, UINTN Original) {
  if (ArmReadCurrentEL () != AARCH64_EL1 || ArmMmuEnabled () ||
      Copy <= SEC_ARENA_BASE || Copy >= SEC_TOP || (Copy & EFI_PAGE_MASK)) return FALSE;
#ifdef PBAM_PSTORE_JOURNAL
  unsigned long long Journal=0;
  if (!journal_descriptor((volatile unsigned *)(UINTN)BOARD_LOG,SEC_FV_BASE,SEC_TOP,&Journal))
    return FALSE; /* Debug profile requires its validated descriptor. */
#endif
#ifdef PBAM_SPLASH_HANDOFF
  PbamSplashPlan Splash;
  if (Original>MAX_UINT32 ||
      !PbamSplashRead((volatile unsigned *)(UINTN)BOARD_LOG,EFI_PAGE_SIZE/sizeof(unsigned),
       (unsigned)Original,SwapBytes32(((CONST UINT32 *)Copy)[1]),&Splash))return FALSE;
#endif
  ARM_MEMORY_REGION_DESCRIPTOR Regions[] = {
    {BOARD_LOG, BOARD_LOG, EFI_PAGE_SIZE, ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK_XP},
    {SEC_FV_BASE, SEC_FV_BASE, SEC_FV_SIZE, ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK_RO},
    {SEC_ARENA_BASE, SEC_ARENA_BASE, Copy - SEC_ARENA_BASE, ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK},
    {Copy, Copy, SEC_TOP - Copy, ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK_XP},
#ifdef PBAM_PSTORE_JOURNAL
    // One reserved diagnostic page only, RW + XN + non-cacheable Device.
    // Never expose this page as allocatable system RAM in a resource HOB.
    {Journal, Journal, EFI_PAGE_SIZE, ARM_MEMORY_REGION_ATTRIBUTE_DEVICE},
#endif
#ifdef PBAM_SPLASH_HANDOFF
    // Validated DDR splash owner only, rounded inside its larger reservation.
    // Device-nGnRnE + XN; never advertised as allocatable RAM, no MDSS MMIO map.
    {Splash.base,Splash.base,Splash.mapped_bytes,ARM_MEMORY_REGION_ATTRIBUTE_DEVICE},
#endif
    {0, 0, 0, 0}
  };
  VOID *Root;
  UINTN Size;
  if (EFI_ERROR (ArmConfigureMmu (Regions, &Root, &Size)) || !ArmMmuEnabled () ||
      Size == 0 || Size > EFI_PAGE_SIZE || (UINTN)Root < SEC_ARENA_BASE ||
      (UINTN)Root > Copy - EFI_PAGE_SIZE) return FALSE;
  for (UINTN Page = SEC_FV_BASE; Page < SEC_TOP; Page += EFI_PAGE_SIZE)
    if (!Identity (Page, Page >= BOARD_LOG)) return FALSE;
#ifdef PBAM_PSTORE_JOURNAL
  if (!Identity((UINTN)Journal,TRUE) || (Translate((UINTN)Journal,TRUE)>>56)!=0 ||
      !(Translate((UINTN)Journal+EFI_PAGE_SIZE,FALSE)&1) ||
      !(Translate((UINTN)Journal-EFI_PAGE_SIZE,FALSE)&1)) return FALSE;
#endif
#ifdef PBAM_SPLASH_HANDOFF
  for(UINTN Page=Splash.base;Page<Splash.base+Splash.mapped_bytes;Page+=EFI_PAGE_SIZE)
    if(!Identity(Page,TRUE) || (Translate(Page,TRUE)>>56)!=0)return FALSE;
  if(!(Translate(Splash.base-EFI_PAGE_SIZE,FALSE)&1) ||
     !(Translate(Splash.base+Splash.mapped_bytes,FALSE)&1))return FALSE;
#endif
  return (Translate (0, FALSE) & 1) && (Translate (Original, FALSE) & 1) &&
         (Translate (SEC_TOP, FALSE) & 1) && (Translate (SEC_FV_BASE - EFI_PAGE_SIZE, FALSE) & 1);
}
