/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "Ppi20IsolatedIrqLifecycle.h"
#define F(c,n) ((c)->flags|=1u<<(n))
static const uint32_t inherited[11]={255,0,0,0,0,1024,256,0,0,2,0};
static const uint32_t priorities[6]={0x400,0x404,0x414,0x4a8,0x4c8,0x520};
static int fail(PbamIsolatedIrq *c,unsigned e,uint32_t k,uint32_t v){
 if(!c->error){c->error=e;c->failed_phase=c->phase;c->failed_key=k;c->failed_value=v;}
 if(c->phase==I20_CLEANUP && !c->cleanup_error)c->cleanup_error=e;
 return -1;
}
static int r32(PbamIsolatedIrq *c,uint64_t a,uint32_t *v){
 return c->ops.read32(c->ops.opaque,a,v)?fail(c,I20_IO,(uint32_t)a,0):0;
}
static int rs(PbamIsolatedIrq *c,unsigned n,uint64_t *v){
 return c->ops.read_sys(c->ops.opaque,n,v)?fail(c,I20_IO,0xffff0100u+n,0):0;
}
static int safe(PbamIsolatedIrq *c){
 PbamIsoCpu v={0};
 if(c->ops.cpu(c->ops.opaque,&v))return fail(c,I20_IO,0xffff0000u,0);
 if(v.current_el!=4 || v.daif!=0x3c0 || v.hz!=I20_HZ || (v.mpidr&0xff00ffffffULL))
  return fail(c,I20_BASELINE,0xffff0001u,(uint32_t)v.daif);
 return 0;
}
/* Attempt bits set only immediately before the callback; reads after an
 * uncertain write may establish a safe cleanup prerequisite, never PASS. */
static int once32(PbamIsolatedIrq *c,unsigned *attempt,uint64_t a,uint32_t v){
 if(*attempt || !c->rw_verified || safe(c))return fail(c,I20_CLEANUP_ERROR,(uint32_t)a,v);
 *attempt=1;
 return c->ops.write32(c->ops.opaque,a,v)?fail(c,I20_IO,(uint32_t)a,v):0;
}
static int once_sys(PbamIsolatedIrq *c,unsigned *attempt,unsigned n,uint64_t v){
 if(*attempt || safe(c))return fail(c,I20_CLEANUP_ERROR,0xffff0100u+n,(uint32_t)v);
 *attempt=1;
 return c->ops.write_sys(c->ops.opaque,n,v)?fail(c,I20_IO,0xffff0100u+n,(uint32_t)v):0;
}
static int ws(PbamIsolatedIrq *c,unsigned n,uint64_t v){
 if(safe(c))return -1;
 return c->ops.write_sys(c->ops.opaque,n,v)?fail(c,I20_IO,0xffff0100u+n,(uint32_t)v):0;
}
static int eq(PbamIsolatedIrq *c,uint64_t a,uint32_t want){
 uint32_t v=0;if(r32(c,a,&v))return -1;
 return v==want?0:fail(c,I20_BASELINE,(uint32_t)a,v);
}
static int enables(PbamIsolatedIrq *c,unsigned armed){
 for(unsigned i=0;i<11;i++)
  if(eq(c,I20_D+0x100+4*i,inherited[i]|((armed && !i)?I20_BIT:0)))return -1;
 return 0;
}
static int preflight(PbamIsolatedIrq *c){
 uint64_t daif=0,now=0;
 if(safe(c) || rs(c,I20_DAIF,&daif) || rs(c,I20_CTL,&c->initial_ctl) ||
    rs(c,I20_CVAL,&c->initial_cval) || rs(c,I20_CNT,&now))return -1;
 if(daif!=0x3c0 || (c->initial_ctl!=0 && c->initial_ctl!=2) || now>~0ULL-I20_HZ)
  return fail(c,I20_BASELINE,0xffff0002u,(uint32_t)c->initial_ctl);
 c->counter_limit=now+I20_HZ;
 if(eq(c,I20_D,1) || eq(c,I20_D+4,0x4ea) || eq(c,I20_D+8,0x1070) ||
    eq(c,I20_C,1) || eq(c,I20_C+4,0xf0) || eq(c,I20_C+8,3) ||
    eq(c,I20_C+0x14,0xf0) || eq(c,I20_C+0xfc,0x20070) || eq(c,I20_C+0x18,1023) ||
    enables(c,0))return -1;
 for(unsigned i=0;i<11;i++)if(eq(c,I20_D+0x300+4*i,0))return -1;
 for(unsigned i=0;i<6;i++)if(eq(c,I20_D+priorities[i],0xa0a0a0a0))return -1;
 if(r32(c,I20_D+0x100,&c->initial_enable) || r32(c,I20_D+0x200,&c->initial_pending))return -1;
 if(c->initial_pending&I20_BIT)return fail(c,I20_BASELINE,(uint32_t)(I20_D+0x200),c->initial_pending);
 F(c,I20_F_PRE);return 0;
}
static int route(PbamIsolatedIrq *c){
 uint64_t now=0,ctl=0;uint32_t pending=0;
 if(rs(c,I20_CNT,&c->start))return -1;
 if(c->start>c->counter_limit-I20_HZ/100)return fail(c,I20_ROUTE_ERROR,0,0);
 c->target=c->start+I20_HZ/1000;c->timer_touched=1;
 if(ws(c,I20_CVAL,c->target) || ws(c,I20_CTL,1))return -1;
 for(unsigned i=0;i<1000000;i++){
  if(rs(c,I20_CNT,&now) || rs(c,I20_CTL,&ctl) || r32(c,I20_D+0x200,&pending))return -1;
  if((ctl&~7ULL) || (ctl&3)!=1 || now<c->start || now>c->counter_limit)
   return fail(c,I20_ROUTE_ERROR,0,0);
  if(pending&I20_BIT){
   /* Reobserve after asynchronous pending; do not compare it to a stale
    * pre-assertion counter/control sample. */
   if(rs(c,I20_CTL,&ctl) || rs(c,I20_CNT,&now))return -1;
   if(ctl!=5 || now<c->target || now<c->start || now-c->start>I20_HZ/100)
    return fail(c,I20_ROUTE_ERROR,0,(uint32_t)ctl);
   c->route_ticks=now-c->start;F(c,I20_F_ROUTE);return 0;
  }
  if(now-c->start>=I20_HZ/100)return fail(c,I20_ROUTE_ERROR,0,0);
 }
 return fail(c,I20_ROUTE_ERROR,0,0);
}
static int off(PbamIsolatedIrq *c){
 uint64_t ctl=0;
 if(rs(c,I20_CTL,&ctl))return -1;
 c->source_off=(ctl&~4ULL)==2;
 return c->source_off?0:fail(c,I20_CLEANUP_ERROR,0xffff0101u,(uint32_t)ctl);
}
static void quiesce_irq(PbamIsolatedIrq *c){
 uint32_t en=0;
 if(!c->irq_stop_attempted)(void)once_sys(c,&c->irq_stop_attempted,I20_CTL,2);
 if(!off(c))F(c,I20_F_SOURCE_OFF);
 if(c->enable_attempted){
  if(!c->disable_attempted)(void)once32(c,&c->disable_attempted,I20_D+0x180,I20_BIT);
  if(!r32(c,I20_D+0x100,&en)){
   c->ppi_disabled=!(en&I20_BIT);
   if(c->ppi_disabled)F(c,I20_F_DISABLED);
  }
 }
 /* Never retry IAR or an uncertain EOI. A token confirmed20 is deactivated
  * only after actual source-off and own-disable observations. */
 if(c->iar_accepted && c->source_off && c->ppi_disabled && !c->eoi_attempted){
  if(!once32(c,&c->eoi_attempted,I20_C+0x10,20))F(c,I20_F_EOI);
 }
}
void PbamIsolatedIrqOnIrq(PbamIsolatedIrq *c,unsigned kind,uint64_t elr,uint64_t spsr,uint64_t x19,uint64_t x20){
 if(!c)return;
 c->irq_count++;c->elr=elr;c->spsr=spsr;c->in_handler=1;
 if(kind!=1 || c->phase!=I20_WAIT || c->stage!=1 || c->irq_count!=1){
  (void)fail(c,I20_TOKEN,0,kind);goto done;
 }
 F(c,I20_F_IRQ);
 if(safe(c))goto done;
 c->iar_attempted=1;
 if(r32(c,I20_C+0xc,&c->iar))goto stop;
 if(c->iar!=20){(void)fail(c,I20_TOKEN,(uint32_t)(I20_C+0xc),c->iar);goto stop;}
 c->iar_accepted=1;F(c,I20_F_IAR);
 if(elr>=c->window_start && elr<c->window_end && !(elr&3) &&
    (spsr&0x3ff)==0x345 && x19==(uint64_t)(uintptr_t)c && x20==c->deadline)F(c,I20_F_FRAME);
 else (void)fail(c,I20_FRAME,0,(uint32_t)spsr);
 uint64_t now=0;
 if(!rs(c,I20_CNT,&now)){
  if(now>=c->target && now<=c->deadline){c->irq_ticks=now-c->start;F(c,I20_F_TIME);}
  else (void)fail(c,I20_TIMEOUT,0,(uint32_t)now);
 }
stop:
 quiesce_irq(c);
done:
 c->in_handler=0;
}
static void cleanup(PbamIsolatedIrq *c){
 c->phase=I20_CLEANUP;c->stage=0;
 c->mask_attempted=1;
 if(c->ops.mask_irq(c->ops.opaque) || safe(c)){
  (void)fail(c,I20_CLEANUP_ERROR,0,0);return;
 }
 if(c->timer_touched){
  if(c->enable_attempted)quiesce_irq(c);
  else if(!c->route_stop_attempted)(void)once_sys(c,&c->route_stop_attempted,I20_CTL,2);
  (void)off(c);
  /* Independent route clear and post-arm clear, each at most once.
   * Do not clear another pending bit, retry an uncertain clear, or pretend
   * a failed/unknown mapping permits a GIC store. */
  if(c->source_off && c->rw_verified){
   if(c->enable_attempted){
    if(c->ppi_disabled && !c->irq_clear_attempted)
     (void)once32(c,&c->irq_clear_attempted,I20_D+0x280,I20_BIT);
   }else if(!c->route_clear_attempted)
    (void)once32(c,&c->route_clear_attempted,I20_D+0x280,I20_BIT);
  }
 }
 if(!r32(c,I20_D+0x100,&c->final_enable) && !r32(c,I20_D+0x200,&c->final_pending) &&
    !r32(c,I20_D+0x300,&c->final_active)){
  if(c->final_enable==c->initial_enable && !(c->final_pending&I20_BIT) && !c->final_active)
   F(c,I20_F_OWN_RESTORED);
  else (void)fail(c,I20_CLEANUP_ERROR,(uint32_t)(I20_D+0x300),c->final_active);
 }
 if(!enables(c,0))F(c,I20_F_ENABLES);
 if(c->isolation.state==2 && !c->isolation.finish_attempted){
  if(PbamPriorityFinish(&c->isolation)) (void)fail(c,I20_PRIORITY,c->isolation.failed_key,c->isolation.failed_value);
 }
 if(c->isolation.flags==0x7f && !c->isolation.cleanup_error)F(c,I20_F_PRIORITY_RESTORED);
 if(c->timer_touched){
  (void)once_sys(c,&c->restore_cval_attempted,I20_CVAL,c->initial_cval);
  (void)once_sys(c,&c->restore_ctl_attempted,I20_CTL,c->initial_ctl);
  if(!rs(c,I20_CTL,&c->final_ctl) && !rs(c,I20_CVAL,&c->final_cval) &&
     (c->final_ctl&~4ULL)==c->initial_ctl && c->final_cval==c->initial_cval)
   F(c,I20_F_TIMER_RESTORED);
  else (void)fail(c,I20_CLEANUP_ERROR,0xffff0101u,(uint32_t)c->final_ctl);
 }
 if(c->hooked){
  c->unhook_attempted=1;
  if(c->ops.hook(c->ops.opaque,0))(void)fail(c,I20_HOOK_ERROR,0,0);
  else {c->hooked=0;F(c,I20_F_UNHOOK);}
 }
 if(c->map_attempted){
  c->restore_map_attempted=1;
  if(c->ops.map(c->ops.opaque,0))(void)fail(c,I20_MAPPING,0,0);
  else {c->rw_verified=0;F(c,I20_F_RO);}
 }
 uint64_t daif=0;
 if(!rs(c,I20_DAIF,&daif) && daif==0x3c0 && !safe(c))F(c,I20_F_CPU);
 else (void)fail(c,I20_CLEANUP_ERROR,0xffff0103u,(uint32_t)daif);
}
int PbamIsolatedIrqRun(PbamIsolatedIrq *c,const PbamIsolatedIrqOps *o,uint64_t lo,uint64_t hi){
 if(!c || !o || !o->cpu || !o->read32 || !o->write32 || !o->write8 ||
    !o->read_sys || !o->write_sys || !o->map || !o->hook || !o->mask_irq ||
    !o->wait_irq || !o->checkpoint || !lo || (lo&3) || (hi&3) || hi<=lo || hi-lo>256)return I20_ARGUMENT;
 if(c->state || c->error || c->map_attempted || c->timer_touched || c->irq_count || c->isolation.state)return I20_STATE;
 c->state=1;
 volatile unsigned char *dst=(void *)&c->ops;
 const unsigned char *src=(const void *)o;
 for(unsigned i=0;i<sizeof(*o);i++)dst[i]=src[i];
 c->window_start=lo;c->window_end=hi;c->iar=~0u;c->phase=I20_PRE;
 if(preflight(c))goto refuse;
 if(o->checkpoint(o->opaque,c)){(void)fail(c,I20_IO,0,0);goto refuse;}
 c->phase=I20_ROUTE;
 if(route(c))goto out;
 c->phase=I20_MAP_CLEAR;
 if(once_sys(c,&c->route_stop_attempted,I20_CTL,2) || off(c))goto out;
 c->map_attempted=1;
 if(o->map(o->opaque,1)){(void)fail(c,I20_MAPPING,0,0);goto out;}
 c->rw_verified=1;F(c,I20_F_RW);
 if(once32(c,&c->route_clear_attempted,I20_D+0x280,I20_BIT))goto out;
 uint32_t pending=0;
 if(r32(c,I20_D+0x200,&pending))goto out;
 if(pending&I20_BIT){(void)fail(c,I20_ROUTE_ERROR,(uint32_t)(I20_D+0x200),pending);goto out;}
 F(c,I20_F_ROUTE_CLEAR);
 c->phase=I20_ISOLATE;
 PbamIsoOps iso={o->opaque,o->cpu,o->read32,o->write32,o->write8};
 if(PbamPriorityBegin(&c->isolation,&iso)){
  (void)fail(c,I20_PRIORITY,c->isolation.failed_key,c->isolation.failed_value);goto out;
 }
 F(c,I20_F_ISOLATION);c->phase=I20_HOOK;c->hook_attempted=1;
 if(o->hook(o->opaque,1)){(void)fail(c,I20_HOOK_ERROR,0,0);goto out;}
 c->hooked=1;F(c,I20_F_HOOK);c->phase=I20_ARM;
 if(rs(c,I20_CNT,&c->start))goto out;
 if(c->start>c->counter_limit-I20_HZ/100){(void)fail(c,I20_TIMEOUT,0,0);goto out;}
 c->target=c->start+I20_HZ/1000;c->deadline=c->start+I20_HZ/100;
 if(ws(c,I20_CVAL,c->target) || once32(c,&c->enable_attempted,I20_D+0x100,I20_BIT) ||
    enables(c,1) || ws(c,I20_CTL,1))goto out;
 if(PbamPriorityCheck(&c->isolation,1)){
  (void)fail(c,I20_PRIORITY,c->isolation.failed_key,c->isolation.failed_value);goto out;
 }
 F(c,I20_F_ARM);c->phase=I20_WAIT;c->stage=1;c->wait_attempted=1;
 if(o->wait_irq(o->opaque,c,c->deadline))(void)fail(c,I20_IO,0,0);
 else F(c,I20_F_WAIT);
 if(c->irq_count!=1 || !c->iar_accepted || !c->eoi_attempted)(void)fail(c,I20_TIMEOUT,0,c->irq_count);
out:
 cleanup(c);
 if(!c->error && (c->flags!=I20_SUCCESS_FLAGS || c->isolation.error || c->isolation.cleanup_error))
  (void)fail(c,I20_CLEANUP_ERROR,0,c->flags);
refuse:
 c->state=2;return (int)c->error;
}
