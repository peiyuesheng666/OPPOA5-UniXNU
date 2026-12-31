/* PBAM00 SDM450 CPU0 GICv2 + ARM Virtual Timer PPI 20 XNU8792 IRQ adapter. */
extern boolean_t pbam_irq_cpu_context(void *args);
extern int pbam_irq_service_timer(void);
#include "gicv2_irq.c"
struct PbamXnuIrq {vm_offset_t cpu; boolean_t installed;};
static struct PbamXnuIrq pbam_irq_state;
static vm_offset_t pbam_gicd_va = 0;
volatile uint32_t pbam_smp_online_mask = 1u;
volatile uint32_t pbam_smp_sgi_sent = 0;
volatile uint32_t pbam_smp_sgi_recv = 0;
volatile uint32_t pbam_smp_sgi_cpu_mask = 0;
volatile uint8_t pbam_gic_target_mask[8] = {0};
volatile uint32_t pbam_panicked = 0;
extern int cpu_number(void);
/* v152/v156: CPU0 phase [272,296), timer [296,317), raw return [317,319).
 * Sequence counts C IRQ entries; phase 0x53 means sleh_irq's final C boundary,
 * not architectural ERET. No controller/timer policy changes. */
/* v161: offline A/B data switch; never changes interrupt servicing policy.
 * Disabled before boot, not a supported runtime toggle. Keep data initialized
 * and externally visible so the same linked image can be patched 1 -> 0. */
__attribute__((used, aligned(4), section("__DATA,__data")))
volatile uint32_t pbam_irq_diag_enabled = 1;
/* v170 compact mode owns +160..238/+240..318 ONLY when verbose IRQ=0.
 * CPU0, interrupts disabled at every call site. No controller policy changes.
 * Rows persist beyond exec/syscall markers; multi-byte snapshots not atomic. */
#include "compact_witness.h"
__attribute__((used, aligned(4), section("__DATA,__data")))
volatile uint32_t pbam_compact_diag_enabled = 1;
static uint32_t pbam_compact_last_intid = 0xfff;
static uint32_t pbam_compact_entries, pbam_compact_exits;
static uint64_t pbam_compact_iq_base, pbam_compact_tp_base;
/* v171: generic restore-boundary witness at IQ bytes 76..78.
 * Cleared at each IRQ entry; NOT an architectural ERET completion proof. */
volatile char *pbam_compact_return_ptr;
static uint64_t pbam_compact_log_base(void) {
 volatile uint64_t *slot=({ extern volatile uint64_t pbam_dslot_buf[32]; pbam_dslot_buf; });
 return slot[3]?slot[3]:slot[0];
}
static void pbam_irq_compact_witness(uint32_t phase) {
 if (pbam_panicked || !pbam_compact_diag_enabled) return;
 switch(phase) {
 case 1: case 0x20: case 0x21: case 0x31: case 0x53: case 0x54: case 0x55: break;
 default:return;
 }
 if (phase==1) pbam_compact_entries++;
 if (phase==0x55) pbam_compact_exits++;
 uint64_t base=pbam_compact_log_base();if(!base)return;
 volatile char *o=(volatile char *)(uintptr_t)(base+160);
 if(base!=pbam_compact_iq_base) {
  PbamCompactInit(o,PbamCompactIqTemplate,sizeof(PbamCompactIqTemplate)-1);
  pbam_compact_iq_base=base;
 }
 pbam_compact_return_ptr=o;
 if(phase==1) { o[76]='-';o[77]='-';o[78]='-'; }
 if(phase==1 || phase==0x21 || phase==0x55) {
  PbamCompactIrqSnapshot(o,pbam_compact_entries,pbam_compact_exits,
   __builtin_arm_rsr64("CNTVCT_EL0"),(uint32_t)__builtin_arm_rsr64("CNTV_TVAL_EL0"),
   (uint32_t)__builtin_arm_rsr64("CNTV_CTL_EL0"),pbam_compact_last_intid,
   __builtin_arm_rsr64("ELR_EL1"));
 }
 PbamCompactIrqPhase(o,phase);
 __asm__ volatile("dsb sy":::"memory");
}
/* Called after the existing ml_set_decrementer hardware/backend write. */
void pbam_timer_program_witness(uint32_t dec,uint64_t rtc_pop) {
 if (pbam_panicked || cpu_number() != 0) return;
 static uint32_t seq;
 if(pbam_irq_diag_enabled || !pbam_compact_diag_enabled)return;
 seq++;
 uint64_t base=pbam_compact_log_base();if(!base)return;
 volatile char *o=(volatile char *)(uintptr_t)(base+240);
 if(base!=pbam_compact_tp_base) {
  PbamCompactInit(o,PbamCompactTpTemplate,sizeof(PbamCompactTpTemplate)-1);
  pbam_compact_tp_base=base;
 }
 PbamCompactTimerSnapshot(o,seq,__builtin_arm_rsr64("CNTVCT_EL0"),dec,
  (uint32_t)__builtin_arm_rsr64("CNTV_TVAL_EL0"),
  (uint32_t)__builtin_arm_rsr64("CNTV_CTL_EL0"),
  (uint32_t)__builtin_arm_rsr64("DAIF"),rtc_pop);
 __asm__ volatile("dsb sy":::"memory");
}
volatile char *pbam_irq_phase_ptr;
void pbam_irq_witness(uint32_t phase) {
 if (cpu_number() != 0) return;
 if (!pbam_irq_diag_enabled) { pbam_irq_phase_ptr = 0; pbam_irq_compact_witness(phase); return; }
 static uint32_t seq;
 static const char hx[] = "0123456789abcdef";
 volatile uint64_t *slot = ({ extern volatile uint64_t pbam_dslot_buf[32]; pbam_dslot_buf; });
 uint64_t base = slot[3] ? slot[3] : slot[0];
 if (phase == 1) seq++;
 if (!base) return;
 volatile char *o = (volatile char *)(uintptr_t)(base + 272);
 uint32_t ms = (uint32_t)(__builtin_arm_rsr64("CNTPCT_EL0") / 19200ULL);
 pbam_irq_phase_ptr=o;
 if (phase == 1) { o[45]='-'; o[46]='-'; } /* reset per IRQ, generic return may replace */
 o[0]='J'; o[1]='=';
 for (int i=0;i<6;i++) o[2+i]=hx[(seq >> ((5-i)*4)) & 15];
 o[8]=' '; o[9]='P'; o[10]='='; o[11]=hx[(phase>>4)&15]; o[12]=hx[phase&15];
 o[13]=' '; o[14]='M'; o[15]='=';
 for (int i=0;i<5;i++) o[16+i]=hx[(ms >> ((4-i)*4)) & 15];
 o[21]=' '; o[22]=' '; o[23]=' ';
 if (phase == 0x53) {
  /* Non-destructive timer and highest-pending interrupt snapshots; never IAR. */
  uint32_t tv=(uint32_t)__builtin_arm_rsr64("CNTV_TVAL_EL0");
  uint32_t ct=(uint32_t)__builtin_arm_rsr64("CNTV_CTL_EL0");
  uint32_t hp=pbam_irq_state.cpu ? *(volatile uint32_t *)(pbam_irq_state.cpu+0x18) : 0xfff;
  volatile char *v=o+24;
  v[0]='V';v[1]='=';
  for(int i=0;i<8;i++) v[2+i]=hx[(tv>>((7-i)*4))&15];
  v[10]=' ';v[11]='C';v[12]='=';v[13]=hx[ct&15];
  v[14]=' ';v[15]='H';v[16]='=';
  for(int i=0;i<3;i++) v[17+i]=hx[(hp>>((2-i)*4))&15];
  v[20]=0;
 }
 __asm__ volatile("dsb sy":::"memory");
}
static uint32_t pbam_irq_read(vm_offset_t base,uint32_t offset) {
 return *(volatile uint32_t *)(base+offset);
}
static int pbam_irq_read32(void *ctx,uint32_t offset,uint32_t *value) {
 struct PbamXnuIrq *s=ctx;
 if(!s || !s->cpu || !value || (offset!=PBAM_GICC_CTLR && offset!=PBAM_GICC_IAR))return 0;
 pbam_irq_witness(offset == PBAM_GICC_IAR ? 0x13 : 0x11);
 *value=pbam_irq_read(s->cpu,offset);
 if(offset==PBAM_GICC_IAR)pbam_compact_last_intid=*value&0x3ffu;
 pbam_irq_witness(offset == PBAM_GICC_IAR ? 0x14 : 0x12);return 1;
}
static int pbam_irq_write32(void *ctx,uint32_t offset,uint32_t value) {
 struct PbamXnuIrq *s=ctx;
 if(!s || !s->cpu || offset!=PBAM_GICC_EOIR)return 0;
 pbam_irq_witness(0x30);
 *(volatile uint32_t *)(s->cpu+offset)=value;
 pbam_irq_witness(0x31);return 1;
}
static void pbam_irq_barrier(void *ctx) {
 (void)ctx;__asm__ volatile("dsb sy\n isb":::"memory");
}
static int pbam_irq_timer(void *ctx) {
 (void)ctx;pbam_irq_witness(0x20);
 int result=pbam_irq_service_timer();
 pbam_irq_witness(0x21);return result;
}
static void pbam_put_hex(volatile char *dst, uint32_t v, int nibbles) {
 static const char hex[] = "0123456789abcdef";
 for (int i = 0; i < nibbles; i++) dst[i] = hex[(v >> ((nibbles - 1 - i)*4)) & 0xf];
}
volatile uint32_t pbam_cpu4_mhz = 0;
volatile uint32_t pbam_c1_remeasure = 0;
static uint32_t pbam_measure_cur_cpu_mhz(void) {
 uint64_t t0 = 0, t1 = 0, cnt = 200000ULL;
 __asm__ volatile("mrs %0, cntvct_el0" : "=r"(t0));
 __asm__ volatile("1: subs %0, %0, #1\n b.ne 1b\n" : "+r"(cnt) :: "cc");
 __asm__ volatile("mrs %0, cntvct_el0" : "=r"(t1));
 uint64_t dt = (t1 > t0) ? (t1 - t0) : 1ULL;
 return (uint32_t)(7680000ULL / dt);
}
static void pbam_xnu_irq_handler(void *target,void *refcon,void *nub,int source) {
 pbam_irq_witness(0x10);
 struct PbamGicEvent event;
 const struct PbamGicOps ops={&pbam_irq_state,pbam_irq_read32,pbam_irq_write32,pbam_irq_barrier,pbam_irq_timer};
 (void)target;(void)refcon;(void)nub;(void)source;
 if(!pbam_irq_state.installed || !pbam_irq_state.cpu)return;
 static uint32_t pbam_irq_count = 0;
 pbam_irq_count++;
 uint32_t c0 = (uint32_t)__builtin_arm_rsr64("CNTV_CTL_EL0");
 enum PbamGicResult res = PbamGicDispatchOne(&ops,&event);
 /* An event cleared to zero on control/IAR failure is not an SGI token.
  * Only UNHANDLED with INTID0 means the dispatch core acquired an active
  * SGI0 and successfully completed EOIR. Never signal on an EOI failure. */
 if (res == PBAM_GIC_UNHANDLED && event.intid == 0u) {
  extern void cpu_signal_handler(void);
  __atomic_add_fetch(&pbam_smp_sgi_recv, 1u, __ATOMIC_RELAXED);
  __atomic_or_fetch(&pbam_smp_sgi_cpu_mask, (1u << (unsigned int)cpu_number()), __ATOMIC_RELAXED);
  if (cpu_number() == 4) {
   uint32_t exp = 1u;
   if (__atomic_compare_exchange_n(&pbam_c1_remeasure, &exp, 2u, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
    pbam_cpu4_mhz = pbam_measure_cur_cpu_mhz();
   }
  }
  cpu_signal_handler();
  return;
 }
 /* Every CPU must fail-stop after an unserviced/failed dispatch. The core
  * has already attempted EOI exactly once for any acquired active token;
  * do not retry EOI, reset a source, mask the controller or return into an
  * interrupt storm. Control/IAR failures also cannot become a valid IRQ.
  * Only the successful SGI0 above, serviced timer and special (no-token)
  * acknowledgement are admitted by this legacy timer/SGI-only adapter.
  * This does NOT register/enable RPM IRQ200 or establish source ownership. */
 if (res != PBAM_GIC_TIMER && res != PBAM_GIC_SPURIOUS) {
  panic("PBAM00: IRQ dispatch failed cpu=%d result=%u intid=%u iar=0x%08x timer=%d",
   cpu_number(), (unsigned int)res, (unsigned int)event.intid,
   (unsigned int)event.raw_iar, event.timer_status);
 }
 if (cpu_number() != 0) {
  return;
 }
 pbam_irq_witness(0x40);
 uint32_t c1 = (uint32_t)__builtin_arm_rsr64("CNTV_CTL_EL0");
 volatile uint64_t *slot = ({ extern volatile uint64_t pbam_dslot_buf[32]; pbam_dslot_buf; });
 uint64_t base = slot[3] ? slot[3] : slot[0];
 if (pbam_irq_diag_enabled && base) {
   volatile char *out = (volatile char *)(uintptr_t)(base + 160);
   out[0]='I'; out[1]='='; pbam_put_hex(out+2, pbam_irq_count, 6);
   out[8]=' '; out[9]='R'; out[10]='='; pbam_put_hex(out+11, (uint32_t)res, 2);
   out[13]=' '; out[14]='D'; out[15]='='; pbam_put_hex(out+16, event.intid, 3);
   out[19]=' '; out[20]='T'; out[21]='='; pbam_put_hex(out+22, (uint32_t)event.timer_status, 2);
   out[24]=' '; out[25]='C'; out[26]='='; pbam_put_hex(out+27, c0, 1); out[28]='>'; pbam_put_hex(out+29, c1, 1);
   static uint32_t pbam_m0 = 0;
   uint32_t ms = (uint32_t)(__builtin_arm_rsr64("CNTPCT_EL0") / 19200ULL);
   if (pbam_m0 == 0) pbam_m0 = ms;
   out[30]=' '; out[31]='M'; out[32]='='; pbam_put_hex(out+33, ms, 5);
   out[38]=' '; out[39]='0'; out[40]='='; pbam_put_hex(out+41, pbam_m0, 5); out[46]=0;
   { /* v150: last IRQ ELR_EL1 & SPSR_EL1 -> base+240 */
     uint64_t elr_v = __builtin_arm_rsr64("ELR_EL1");
     uint32_t spsr_v = (uint32_t)__builtin_arm_rsr64("SPSR_EL1");
     volatile char *r = (volatile char *)(uintptr_t)(base + 240);
     r[0]='I'; r[1]='R'; r[2]=':';
     pbam_put_hex(r+3, (uint32_t)(elr_v >> 32), 8);
     pbam_put_hex(r+11, (uint32_t)elr_v, 8);
     r[19]=' '; r[20]='S'; r[21]=':';
     pbam_put_hex(r+22, spsr_v, 8);
     r[30]=' '; r[31]=' ';
   }

   __asm__ volatile("dsb sy":::"memory");
 }
}
static uint32_t pbam_xnu_adopt_irq(void *args) {
 (void)args;
 if(pbam_irq_state.installed)return 1;
 vm_offset_t dist = ml_io_map(0x0b000000ULL, 0x1000);
 vm_offset_t cpu  = ml_io_map(0x0b002000ULL, 0x1000);
 if(!dist || !cpu)panic("PBAM00: ml_io_map GIC failed");
 *(volatile uint32_t *)(cpu + 4) = 0xf0u;
 *(volatile uint8_t *)(dist + 0x400 + 0) = 0x80u;
 *(volatile uint8_t *)(dist + 0x400 + PBAM_VIRTUAL_TIMER_INTID) = 0x80u;
 *(volatile uint32_t *)(dist + 0x100) = (1u << PBAM_VIRTUAL_TIMER_INTID) | 1u;
 *(volatile uint32_t *)(cpu + PBAM_GICC_CTLR) = 1u;
 *(volatile uint32_t *)(dist + 0) = 1u;
 __asm__ volatile("dsb sy\n isb":::"memory");
 pbam_gicd_va = dist;
 {
  uint32_t it0 = *(volatile uint32_t *)(dist + 0x800u) & 0xffu;
  pbam_gic_target_mask[0] = (uint8_t)(it0 ? it0 : 1u);
 }
 pbam_irq_state.cpu = cpu;
 ml_install_interrupt_handler(NULL, 0, &pbam_irq_state, pbam_xnu_irq_handler, &pbam_irq_state);
 pbam_irq_state.installed = TRUE;
 return 1;
}

void pbam_gic_send_sgi(unsigned int target_cpu) {
 if (!pbam_gicd_va || target_cpu >= 8u) return;
 uint8_t mask = pbam_gic_target_mask[target_cpu];
 if (!mask) mask = (uint8_t)(1u << target_cpu);
 __atomic_add_fetch(&pbam_smp_sgi_sent, 1u, __ATOMIC_RELAXED);
 __asm__ volatile("dsb ishst" ::: "memory");
 *(volatile uint32_t *)(pbam_gicd_va + 0xF00u) = ((uint32_t)mask << 16) | 0x8000u | 0u;
}
void pbam_xnu_init_secondary_gic(void) {
 int cn = cpu_number();
 if (!pbam_irq_state.installed || !pbam_gicd_va || !pbam_irq_state.cpu || cn <= 0 || cn >= 8) {
  return;
 }
 *(volatile uint32_t *)(pbam_irq_state.cpu + 4) = 0xf0u;
 *(volatile uint8_t *)(pbam_gicd_va + 0x400 + 0) = 0x80u;
 *(volatile uint8_t *)(pbam_gicd_va + 0x400 + PBAM_VIRTUAL_TIMER_INTID) = 0x80u;
 *(volatile uint32_t *)(pbam_gicd_va + 0x100) = (1u << PBAM_VIRTUAL_TIMER_INTID) | 1u;
 *(volatile uint32_t *)(pbam_irq_state.cpu + PBAM_GICC_CTLR) = 1u;
 __asm__ volatile("dsb sy\n isb" ::: "memory");
 {
  uint32_t itn = *(volatile uint32_t *)(pbam_gicd_va + 0x800u) & 0xffu;
  pbam_gic_target_mask[cn] = (uint8_t)(itn ? itn : (1u << cn));
 }
 ml_install_interrupt_handler(NULL, 0, &pbam_irq_state, pbam_xnu_irq_handler, &pbam_irq_state);
 if (cn == 4) {
  pbam_cpu4_mhz = pbam_measure_cur_cpu_mhz();
 }
 __atomic_or_fetch(&pbam_smp_online_mask, (1u << cn), __ATOMIC_RELEASE);
}
