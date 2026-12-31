// SPDX-License-Identifier: BSD-2-Clause-Patent
// Actual current PE handler and dispatch core; host arrays, not live GIC MMIO.
#include <assert.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uintptr_t vm_offset_t;
typedef int boolean_t;
#define TRUE 1
static int cpu, signal_calls, timer_calls, timer_result;
static uint32_t regs[1024];
volatile uint64_t pbam_dslot_buf[32];
static uint64_t mock_sysreg(const char *name) {
 return strcmp(name,"CNTV_CTL_EL0") == 0 ? 1u : 0u;
}
#define __builtin_arm_rsr64(name) mock_sysreg(name)
boolean_t pbam_irq_cpu_context(void *args) { (void)args; return 1; }
int pbam_irq_service_timer(void) { timer_calls++; return timer_result; }
int cpu_number(void) { return cpu; }
void cpu_signal_handler(void) {
 // The existing adapter's successful-SGI EOI ordering is not changed here.
 assert((regs[0x10 / 4] & 0x3ffu) == 0u);
 signal_calls++;
}
static vm_offset_t ml_io_map(uint64_t p, unsigned long n) {
 (void)p; (void)n; abort();
}
static void ml_install_interrupt_handler(void *a, int b, void *c,
 void (*d)(void *,void *,void *,int), void *e) {
 (void)a; (void)b; (void)c; (void)d; (void)e; abort();
}

static jmp_buf failure;
static int panic_calls, panic_cpu, panic_timer;
static uint32_t panic_result, panic_id, panic_raw;
static _Noreturn void panic(const char *format, ...) {
 // Observe a terminal IRQ failure, not a real XNU panic/recovery or watchdog.
 assert(strstr(format, "PBAM00: IRQ dispatch failed") == format);
 va_list ap;
 va_start(ap, format);
 panic_cpu = va_arg(ap, int);
 panic_result = va_arg(ap, unsigned int);
 panic_id = va_arg(ap, unsigned int);
 panic_raw = va_arg(ap, unsigned int);
 panic_timer = va_arg(ap, int);
 va_end(ap);
 panic_calls++;
 longjmp(failure, 1);
}
#include "xnu_irq_adapter.inc"

static unsigned cases;
static int invoke(void) {
 if (setjmp(failure) == 0) {
  pbam_xnu_irq_handler(NULL,NULL,NULL,0);
  return 0;
 }
 return 1;
}
static void check_failure(enum PbamGicResult result, uint32_t raw, int timer) {
 assert(panic_calls == 1 && panic_cpu == cpu);
 assert(panic_result == (uint32_t)result && panic_raw == raw);
 assert(panic_id == (raw & 0x3ffu) && panic_timer == timer);
}

static void reset(uint32_t ctl, uint32_t raw) {
 memset(regs,0,sizeof(regs));
 regs[PBAM_GICC_CTLR / 4] = ctl;
 regs[PBAM_GICC_IAR / 4] = raw;
 regs[PBAM_GICC_EOIR / 4] = UINT32_MAX;
 pbam_irq_state.installed = TRUE;
 pbam_irq_state.cpu = (vm_offset_t)regs;
 pbam_irq_diag_enabled = pbam_compact_diag_enabled = 0;
 pbam_smp_sgi_recv = pbam_smp_sgi_cpu_mask = 0;
 pbam_c1_remeasure = 0;
 signal_calls = timer_calls = timer_result = panic_calls = 0;
 panic_cpu = panic_timer = -99;
 panic_result = panic_id = panic_raw = UINT32_MAX;
}
static void check(unsigned signal, unsigned timer) {
 assert(signal_calls == (int)signal && timer_calls == (int)timer);
 assert(pbam_smp_sgi_recv == signal);
 assert(pbam_smp_sgi_cpu_mask == (signal ? 1u << cpu : 0u));
 cases++;
}
int main(void) {
 for (cpu = 0; cpu < 8; cpu++) {
  // No valid IAR is acquired on disabled/split-mode failures. The core clears
  // its diagnostic event to zero; that zero must not masquerade as SGI0.
  const uint32_t bad_ctl[] = {0u,1u<<9,1u<<10,1u|(1u<<9),
                              1u|(1u<<10),1u|(1u<<9)|(1u<<10)};
  for (unsigned n = 0; n < sizeof(bad_ctl)/sizeof(bad_ctl[0]); n++) {
   reset(bad_ctl[n],0u);
   assert(invoke() == 1);
   check(0,0);
   check_failure(bad_ctl[n] ? PBAM_GIC_SPLIT_EOI_UNSUPPORTED : PBAM_GIC_DISABLED, 0u, 0);
   assert(regs[PBAM_GICC_EOIR / 4] == UINT32_MAX);
  }
  for (uint32_t id = 0; id < 1024; id++) {
   for (uint32_t sender = 0; sender < 8; sender++) {
    const uint32_t raw = id | sender << 10;
    reset(1u,raw);
    const int unhandled = id != 0u && id != PBAM_VIRTUAL_TIMER_INTID && id < 1020u;
    assert(invoke() == unhandled);
    check(id == 0u, id == PBAM_VIRTUAL_TIMER_INTID);
    assert(regs[PBAM_GICC_EOIR / 4] == (id < 1020u ? raw : UINT32_MAX));
    if (unhandled) check_failure(PBAM_GIC_UNHANDLED, raw, 0);
    else assert(panic_calls == 0);
   }
  }
  reset(1u,PBAM_VIRTUAL_TIMER_INTID); timer_result = -1;
  assert(invoke() == 1); check(0,1);
  check_failure(PBAM_GIC_TIMER_FAILED, PBAM_VIRTUAL_TIMER_INTID, -1);
  assert(regs[PBAM_GICC_EOIR / 4] == PBAM_VIRTUAL_TIMER_INTID);
  reset(1u,0u); pbam_irq_state.installed = 0;
  assert(invoke() == 0); check(0,0);
  assert(regs[PBAM_GICC_EOIR / 4] == UINT32_MAX);
  reset(1u,0u); pbam_irq_state.cpu = 0;
  assert(invoke() == 0); check(0,0);
  assert(regs[PBAM_GICC_EOIR / 4] == UINT32_MAX);
 }
 printf("PBAM00 current PE SGI and all-CPU IRQ fail-stop: %u host-only cases PASS; 8 CPU contexts\n",cases);
 return 0;
}
