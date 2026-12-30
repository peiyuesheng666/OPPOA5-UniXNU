/* PBAM00 test-only early recovery backend.
 * It is compiled only by the explicit --test-guard candidate build.
 * The addresses come from the captured PBAM00 DTB and ACK source review.
 * No Release profile may link this file.
 */
#include "DebugGuard.h"


#include "PonRecovery.h"
#if defined(PBAM_DUAL_PON_EXPERIMENT) && !defined(PBAM_WARM_ROUTE_EXPERIMENT)
#error Dual-PON experiment requires the warm-route experiment
#endif
#ifdef PBAM_WARM_ROUTE_EXPERIMENT
#if !defined(PBAM_DEBUG_GUARD) || !defined(PBAM_ROUTE_PROBE)
#error Warm hardware binding is only for explicit debug route experiments
#endif
#include "WarmPonAdapter.h"
#endif
#define A5_WDT_BASE      0x0b017000U
#define WDT_RESET        0x004U
#define WDT_ENABLE       0x008U
#define WDT_BARK         0x010U
#define WDT_BITE         0x014U

static inline void barrier(void) {
  __asm__ volatile ("dsb sy" ::: "memory");
}
static inline unsigned mmio_read(unsigned address) {
  unsigned value = *(volatile unsigned *)(unsigned long)address;
  barrier();
  return value;
}
static inline void mmio_write(unsigned address, unsigned value) {
  *(volatile unsigned *)(unsigned long)address = value;
  barrier();
}

static uint32_t pon_read(void *ctx, uint32_t addr) {
  (void)ctx;
  return mmio_read(addr);
}
static void pon_write(void *ctx, uint32_t addr, uint32_t value) {
  (void)ctx;
  mmio_write(addr, value);
}
static void pon_order(void *ctx) { (void)ctx; barrier(); }

/* Only reachable after independent reset-route validation. Board entry is EL1,
 * MMU off. A successful register readback is NOT route validation. */
static int prearm_recovery(void) {
  PonIo bus;
  bus.ctx = 0;
  bus.read32 = pon_read;
  bus.write32 = pon_write;
  bus.barrier = pon_order;
#ifdef PBAM_WARM_ROUTE_EXPERIMENT
  /* Explicit experiment only. No default build currently selects this path.
   * Clock readbacks and PMIC readback are NOT reset-route validation. */
  WarmClock clock;
  PbamWarmArmClock(&clock);
#ifdef PBAM_DUAL_PON_EXPERIMENT
  DualWarmResult result;
  return PbamPrepareDualWarmViaPon(&bus, &clock, &result) == PON_OK;
#else
  WarmResult result;
  return PbamPrepareWarmViaPon(&bus, &clock, &result) == PON_OK;
#endif
#else
  unsigned channel;
  return PonFindChannel(&bus, 0, 8, &channel) == PON_OK &&
         PonSetRecoveryReason(&bus, channel) == PON_OK;
#endif
}

/* SYSTEM_RESET has no boot-mode argument. PON retention is not guaranteed. */
static int reset_to_recovery(void) {
  register unsigned long id __asm__("x0") = 0x84000009UL;
  __asm__ volatile ("dsb sy\n smc #0\n isb" : "+r"(id) ::
                    "x1", "x2", "x3", "cc", "memory");
  return 0;
}

static int verify_recovery_contract(void) {
  /* Only the isolated experimental build may test the unproven route. */
#ifdef PBAM_ROUTE_PROBE
  return 1;
#else
  return 0;
#endif
}

static int read32(unsigned address, unsigned *value) {
  if (!value || (address != A5_WDT_BASE + WDT_ENABLE &&
                 address != A5_WDT_BASE + WDT_BARK &&
                 address != A5_WDT_BASE + WDT_BITE &&
                 address != A5_WDT_BASE + WDT_RESET)) return 0;
  *value = mmio_read(address);
  return 1;
}

static int write32(unsigned address, unsigned value) {
  if (address != A5_WDT_BASE + WDT_ENABLE &&
      address != A5_WDT_BASE + WDT_BARK &&
      address != A5_WDT_BASE + WDT_BITE &&
      address != A5_WDT_BASE + WDT_RESET) return 0;
  mmio_write(address, value);
  return 1;
}

// Runtime stack storage: no stores to an unvalidated board log page.
void BoardRecoveryBackend(GuardIo *io) {
  io->verify_recovery_contract = verify_recovery_contract;
  io->prearm_recovery = prearm_recovery;
  io->reset_to_recovery = reset_to_recovery;
  io->read32 = read32;
  io->write32 = write32;
}
