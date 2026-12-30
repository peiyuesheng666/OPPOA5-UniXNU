/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "Ppi20IrqLifecycle.h"
#define F(c,n) ((c)->flags|=1u<<(n))
static int fail(PbamPpi20Context *c,unsigned e){if(!c->error){c->error=e;c->failed_phase=c->phase;}return -1;}
static int reject(PbamPpi20Context *c,uint32_t key,uint32_t value){
 if(!c->preflight_key && c->phase==1){c->preflight_key=key;c->preflight_observed=value;}
 return fail(c,PPI20_PREFLIGHT);
}
static int r32(PbamPpi20Context *c,uint64_t a,uint32_t *v){return c->ops.read32(c->ops.opaque,a,v)?fail(c,PPI20_IO):0;}
static int w32(PbamPpi20Context *c,uint64_t a,uint32_t v){return c->ops.write32(c->ops.opaque,a,v)?fail(c,PPI20_IO):0;}
static int rs(PbamPpi20Context *c,unsigned n,uint64_t *v){return c->ops.read_sys(c->ops.opaque,n,v)?fail(c,PPI20_IO):0;}
static int ws(PbamPpi20Context *c,unsigned n,uint64_t v){return c->ops.write_sys(c->ops.opaque,n,v)?fail(c,PPI20_IO):0;}
static int eq(PbamPpi20Context *c,uint64_t a,uint32_t want){uint32_t v;return r32(c,a,&v)?-1:(v==want?0:reject(c,(uint32_t)a,v));}
static int ctl_off(PbamPpi20Context *c){uint64_t v;return rs(c,PPI20_CTL,&v)?-1:((v&~4ULL)==2?0:fail(c,PPI20_CLEANUP));}
static int enables(PbamPpi20Context *c,uint32_t bank0){
 uint32_t v;
 for(unsigned bank=0;bank<11;bank++){
  if(r32(c,PPI20_D+0x100+4*bank,&v))return -1;
  if(v!=(bank?0:bank0))return reject(c,(uint32_t)(PPI20_D+0x100+4*bank),v);
 }
 return 0;
}
static int preflight(PbamPpi20Context *c){
 uint64_t daif,hz=0;uint32_t v;
 /* The native wrapper independently checks EL1/primaryCPU/19.2MHz/VBAR.
  * Counter here is the actual virtual counter, not an externally supplied
  * timing result. Initial disabled full control must be exactly0 or2. */
 if(rs(c,PPI20_DAIF,&daif)||rs(c,PPI20_CTL,&c->initial_ctl)||
    rs(c,PPI20_CVAL,&c->initial_cval)||rs(c,PPI20_CNT,&hz))return -1;
 if(daif!=0x3c0)return reject(c,0xffff0001u,(uint32_t)daif);
 if(c->initial_ctl!=0 && c->initial_ctl!=2)return reject(c,0xffff0002u,(uint32_t)c->initial_ctl);
 if(hz>~0ULL-PPI20_HZ)return reject(c,0xffff0003u,(uint32_t)(hz>>32));
 c->guarded_counter_limit=hz+PPI20_HZ;
 if(eq(c,PPI20_D,1)||eq(c,PPI20_D+4,0x4ea)||eq(c,PPI20_D+8,0x1070)||
    eq(c,PPI20_D+0x414,0xa0a0a0a0)||eq(c,PPI20_C+0xfc,0x20070)||
    eq(c,PPI20_C,1)||eq(c,PPI20_C+4,0xf0)||eq(c,PPI20_C+8,3)||
    eq(c,PPI20_C+0x14,0xf0)||eq(c,PPI20_C+0x18,1023))return -1;
 /* Never infer group access from IGROUPR0 or write ICFGR1. Original full
  * driver initialization is intentionally NOT called. Require every SPI
  * disabled/inactive in the accessible view. Never turn off another source. */
 if(r32(c,PPI20_D+0x100,&c->initial_enable))return -1;
 if(c->initial_enable!=0xff)return reject(c,(uint32_t)(PPI20_D+0x100),c->initial_enable);
 if(r32(c,PPI20_D+0x200,&c->initial_pending))return -1;
 if(c->initial_pending&(0xffu|PPI20_BIT))return reject(c,(uint32_t)(PPI20_D+0x200),c->initial_pending);
 if(enables(c,c->initial_enable))return -1;
 for(unsigned bank=0;bank<11;bank++){
  if(r32(c,PPI20_D+0x300+4*bank,&v))return -1;
  if(v)return reject(c,(uint32_t)(PPI20_D+0x300+4*bank),v);
 }
 F(c,PPI20_F_PREFLIGHT);return 0;
}
/* Only a bounded counter poll while I remains masked. A timer whose output
 * does NOT assert this board's PPI20 refuses BEFORE any GIC write/IRQ unmask.
 * It does not redirect another interrupt or alter security/trigger routing. */
static int route(PbamPpi20Context *c){
 uint64_t now,ctl;uint32_t pending;
 if(rs(c,PPI20_CNT,&c->start))return -1;
 c->target=c->start+PPI20_HZ/1000;
 c->timer_touched=1;
 if(ws(c,PPI20_CVAL,c->target)||ws(c,PPI20_CTL,1))return -1;
 for(unsigned i=0;i<1000000;i++){
  if(rs(c,PPI20_CNT,&now)||rs(c,PPI20_CTL,&ctl)||r32(c,PPI20_D+0x200,&pending))return -1;
  if(ctl&~7ULL || (ctl&3)!=1 || now<c->start || now>c->guarded_counter_limit)return fail(c,PPI20_ROUTE);
  if(pending&PPI20_BIT){
   c->own_pending=1;
   /* Counter/ISTATUS/pending are sequential asynchronous observations. The
    * signal can assert BETWEEN the preceding counter/control and pending
    * loads. Re-observe control+counter after pending, never reject a real
    * transition merely by comparing against an older pre-assertion sample. */
   if(rs(c,PPI20_CTL,&ctl)||rs(c,PPI20_CNT,&now))return -1;
   if(ctl&~7ULL || (ctl&7)!=5 || now<c->target)return fail(c,PPI20_EARLY);
   if(now<c->start || now-c->start>PPI20_HZ/100)return fail(c,PPI20_ROUTE);
   c->route_ticks=now-c->start;F(c,PPI20_F_ROUTE);return 0;
  }
  if(now-c->start>=PPI20_HZ/100)return fail(c,PPI20_ROUTE);
 }
 return fail(c,PPI20_ROUTE);
}
void PbamPpi20OnIrq(PbamPpi20Context *c,unsigned kind,uint64_t elr,uint64_t spsr,uint64_t x19,uint64_t x20){
 if(!c)return;
 c->irq_count++;c->elr=elr;c->spsr=spsr;c->in_handler=1;
 if(kind!=1 || c->stage!=1 || c->irq_count!=1){fail(c,PPI20_UNEXPECTED);goto done;}
 F(c,PPI20_F_IRQ);
 /* Acknowledge BEFORE deasserting a level source. Deassert-before-IAR could
  * withdraw the pending IRQ and turn the read into spurious1023. */
 c->iar_reads++;
 if(r32(c,PPI20_C+0xc,&c->iar))goto stop;
 if(c->iar==20)F(c,PPI20_F_IAR);else fail(c,PPI20_UNEXPECTED);
 if(elr>=c->window_start && elr<c->window_end && !(elr&3) &&
    (spsr&0x3ff)==0x345 && x19==(uint64_t)(uintptr_t)c && x20==c->expected_deadline)
  F(c,PPI20_F_CONTEXT);
 else fail(c,PPI20_CONTEXT);
 if(rs(c,PPI20_CNT,&c->irq_count_at))goto stop;
 if(c->irq_count_at>=c->target && c->irq_count_at<=c->expected_deadline){
  c->irq_ticks=c->irq_count_at-c->start;F(c,PPI20_F_TIME);
 }else fail(c,PPI20_EARLY);
stop:
 (void)ws(c,PPI20_CTL,2);
 if(!ctl_off(c))F(c,PPI20_F_OFF);
 if(!w32(c,PPI20_D+0x180,PPI20_BIT))c->enable_maybe=0;
 /* Never EOI an unexpected/unowned token. Even a failure with expected20
  * must deactivate that OWN accepted token after disabling our timer. */
 if(c->iar_reads==1 && c->iar==20 && (c->flags&(1u<<PPI20_F_OFF)) && !c->enable_maybe){
  c->eoi_writes++;
  if(!w32(c,PPI20_C+0x10,c->iar))F(c,PPI20_F_EOI);
 }
done:
 c->in_handler=0;
}
static void cleanup(PbamPpi20Context *c){
 uint64_t v,cv;int timer_ok=1;
 c->phase=6;c->stage=0;
 if(c->ops.mask_irq(c->ops.opaque))fail(c,PPI20_CLEANUP);
 if(c->timer_touched){
  if(ws(c,PPI20_CTL,2))timer_ok=0;
  if(c->enable_maybe && !w32(c,PPI20_D+0x180,PPI20_BIT))c->enable_maybe=0;
  /* If the handler could not safely deactivate its own token, make ONE
   * deferred EOI attempt after timer-off and PPI-disable have been observed.
   * Never retry an uncertain prior EOI, and never EOI an unknown token. */
  if(c->iar_reads==1 && c->iar==20 && !c->eoi_writes && !c->enable_maybe && !ctl_off(c)){
   c->eoi_writes++;
   if(!w32(c,PPI20_C+0x10,c->iar))F(c,PPI20_F_EOI);
  }
  if(c->own_pending && c->rw_verified && w32(c,PPI20_D+0x280,PPI20_BIT))timer_ok=0;
  if(ws(c,PPI20_CVAL,c->initial_cval)||ws(c,PPI20_CTL,c->initial_ctl))timer_ok=0;
  /* ISTATUS is read-only/time-dependent. Restore writable ENABLE/IMASK and
   * the exact original CVAL, not an invented ability to restore elapsed time. */
  if(rs(c,PPI20_CTL,&c->final_ctl)||rs(c,PPI20_CVAL,&cv))timer_ok=0;
  else if((c->final_ctl&~4ULL)!=c->initial_ctl || cv!=c->initial_cval)timer_ok=0;
  if(timer_ok)F(c,PPI20_F_TIMER_RESTORED);else fail(c,PPI20_CLEANUP);
 }
 if(!r32(c,PPI20_D+0x100,&c->final_enable) &&
    !r32(c,PPI20_D+0x200,&c->final_pending) &&
    !r32(c,PPI20_D+0x300,&c->final_active)){
  if(c->final_enable==c->initial_enable && !(c->final_pending&PPI20_BIT) && !c->final_active)
   F(c,PPI20_F_PPI_RESTORED);
  else fail(c,PPI20_CLEANUP);
 }
 if(!enables(c,c->initial_enable))F(c,PPI20_F_ENABLES);
 if(!rs(c,PPI20_DAIF,&v) && v==0x3c0)F(c,PPI20_F_DAIF_RESTORED);
 else fail(c,PPI20_CLEANUP);
 if(c->hooked){
  if(c->ops.hook(c->ops.opaque,0))fail(c,PPI20_CLEANUP);
  else {c->hooked=0;F(c,PPI20_F_UNHOOK);}
 }
 if(c->rw_attempted){
  if(c->ops.map(c->ops.opaque,0))fail(c,PPI20_CLEANUP);
  else {c->rw_verified=0;F(c,PPI20_F_RO);}
 }else F(c,PPI20_F_RO);
}
int PbamPpi20Run(PbamPpi20Context *c,const PbamPpi20Ops *ops,uint64_t window_start,uint64_t window_end){
 if(!c||!ops||!ops->read32||!ops->write32||!ops->read_sys||!ops->write_sys||
    !ops->map||!ops->hook||!ops->mask_irq||!ops->wait_irq||!ops->checkpoint||!window_start||
    (window_start&3)||(window_end&3)||window_end<=window_start||window_end-window_start>256)
  return PPI20_BAD_ARG;
 /* Context zeroing is explicit, avoiding a compiler-emitted libc dependency. */
 volatile unsigned char *z=(void *)c;for(unsigned i=0;i<sizeof(*c);i++)z[i]=0;
 volatile unsigned char *dst=(void *)&c->ops;const unsigned char *src=(const void *)ops;
 for(unsigned i=0;i<sizeof(*ops);i++)dst[i]=src[i];
 c->window_start=window_start;c->window_end=window_end;c->iar=~0u;c->phase=1;
 if(preflight(c))return (int)c->error;
 if(c->ops.checkpoint(c->ops.opaque,c)){fail(c,PPI20_IO);return (int)c->error;}
 c->phase=2;
 if(c->ops.hook(c->ops.opaque,1)){fail(c,PPI20_HOOK);return (int)c->error;}
 c->hooked=1;F(c,PPI20_F_HOOK);
 if(route(c))goto out;
 c->phase=3;
 if(ws(c,PPI20_CTL,2)||ctl_off(c))goto out;
 c->rw_attempted=1;
 if(c->ops.map(c->ops.opaque,1)){fail(c,PPI20_MAPPING);goto out;}
 c->rw_verified=1;F(c,PPI20_F_RW);
 if(w32(c,PPI20_D+0x280,PPI20_BIT))goto out;
 uint32_t pending;
 if(r32(c,PPI20_D+0x200,&pending))goto out;
 if(pending&PPI20_BIT){fail(c,PPI20_ROUTE);goto out;}
 if(enables(c,c->initial_enable))goto out;
 c->phase=4;
 if(rs(c,PPI20_CNT,&c->start))goto out;
 c->target=c->start+PPI20_HZ/1000;c->expected_deadline=c->start+PPI20_HZ/100;
 if(ws(c,PPI20_CVAL,c->target))goto out;
 c->enable_maybe=1;
 if(w32(c,PPI20_D+0x100,PPI20_BIT))goto out;
 if(enables(c,c->initial_enable|PPI20_BIT))goto out;
 if(ws(c,PPI20_CTL,1))goto out;
 F(c,PPI20_F_ARMED);c->phase=5;c->stage=1;
 if(c->ops.wait_irq(c->ops.opaque,c,c->expected_deadline))fail(c,PPI20_IO);
 else F(c,PPI20_F_WAIT);
 if(c->irq_count!=1 || c->iar_reads!=1 || c->eoi_writes!=1)fail(c,PPI20_TIMEOUT);
out:
 cleanup(c);
 if(!c->error && c->flags!=PPI20_EXPECTED_FLAGS)fail(c,PPI20_CLEANUP);
 return (int)c->error;
}
