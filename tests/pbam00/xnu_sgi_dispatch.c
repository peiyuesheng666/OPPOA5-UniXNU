// SPDX-License-Identifier: BSD-2-Clause-Patent
// Actual current PE handler and dispatch core; host arrays, not live GIC MMIO.
#include <assert.h>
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
static void panic(const char *message) { (void)message; abort(); }
#include "xnu_irq_adapter.inc"
static unsigned cases;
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
 signal_calls = timer_calls = timer_result = 0;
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
   pbam_xnu_irq_handler(NULL,NULL,NULL,0);
   check(0,0);
   assert(regs[PBAM_GICC_EOIR / 4] == UINT32_MAX);
  }
  for (uint32_t id = 0; id < 1024; id++) {
   for (uint32_t sender = 0; sender < 8; sender++) {
    const uint32_t raw = id | sender << 10;
    reset(1u,raw);
    pbam_xnu_irq_handler(NULL,NULL,NULL,0);
    check(id == 0u, id == PBAM_VIRTUAL_TIMER_INTID);
    assert(regs[PBAM_GICC_EOIR / 4] == (id < 1020u ? raw : UINT32_MAX));
   }
  }
  reset(1u,PBAM_VIRTUAL_TIMER_INTID); timer_result = -1;
  pbam_xnu_irq_handler(NULL,NULL,NULL,0); check(0,1);
  reset(1u,0u); pbam_irq_state.installed = 0;
  pbam_xnu_irq_handler(NULL,NULL,NULL,0); check(0,0);
  assert(regs[PBAM_GICC_EOIR / 4] == UINT32_MAX);
  reset(1u,0u); pbam_irq_state.cpu = 0;
  pbam_xnu_irq_handler(NULL,NULL,NULL,0); check(0,0);
  assert(regs[PBAM_GICC_EOIR / 4] == UINT32_MAX);
 }
 printf("PBAM00 current PE SGI dispatch: %u host-only cases PASS; 8 CPU contexts\n",cases);
 return 0;
}
