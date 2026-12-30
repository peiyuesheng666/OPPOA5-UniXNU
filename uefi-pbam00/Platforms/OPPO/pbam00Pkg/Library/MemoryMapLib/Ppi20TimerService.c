/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "Ppi20TimerService.h"
#define D PBAM_ISO_D
#define C PBAM_ISO_C
#define BIT PBAM_ISO_BIT
static const uint32_t inherited[11]={255,0,0,0,0,1024,256,0,0,2,0};
static int fail(PbamTimerService *s,unsigned e){
 if(!s->error)s->error=e;
 if(s->state==SV_CLOSING && !s->cleanup_error)s->cleanup_error=e;
 if(s->state!=SV_CLOSING)s->state=SV_FAULT;
 return (int)e;
}
static int safe(PbamTimerService *s){
 PbamIsoCpu c={0};
 if(s->ops.gic.cpu(s->ops.gic.opaque,&c))return fail(s,SV_IO);
 if(c.current_el!=4 || c.daif!=0x3c0 || c.hz!=PBAM_TIMER_HZ || (c.mpidr&0xff00ffffffULL))return fail(s,SV_CONTEXT);
 return 0;
}
static int rd(PbamTimerService *s,uint64_t a,uint32_t *v){return s->ops.gic.read32(s->ops.gic.opaque,a,v)?fail(s,SV_IO):0;}
static int rs(PbamTimerService *s,unsigned n,uint64_t *v){return s->ops.read_sys(s->ops.gic.opaque,n,v)?fail(s,SV_IO):0;}
static int wr(PbamTimerService *s,uint64_t a,uint32_t v){
 if(!s->map_ready || safe(s))return fail(s,SV_CONTEXT);
 return s->ops.gic.write32(s->ops.gic.opaque,a,v)?fail(s,SV_IO):0;
}
static int ws(PbamTimerService *s,unsigned n,uint64_t v){
 if(safe(s))return (int)s->error;
 s->timer_touched=1;
 return s->ops.write_sys(s->ops.gic.opaque,n,v)?fail(s,SV_IO):0;
}
static int banks(PbamTimerService *s,unsigned armed){
 uint32_t v=0;
 for(unsigned i=0;i<11;i++){
  if(rd(s,D+0x100+4*i,&v))return (int)s->error;
  if(v!=(inherited[i]|((armed && !i)?BIT:0)))return fail(s,SV_BASELINE);
  if(rd(s,D+0x300+4*i,&v))return (int)s->error;
  if(v)return fail(s,SV_BASELINE);
 }
 return 0;
}
/* Source-off and own-disable are verified even when a previous callback was
 * uncertain. Observation can permit cleanup, never erase the latched error. */
static int off(PbamTimerService *s){
 uint64_t ctl=0;if(rs(s,SV_CTL,&ctl))return (int)s->error;
 if((ctl&~4ULL)==2)return 0;
 if(s->off_uncertain)return fail(s,SV_CLEANUP);
 s->off_uncertain=1;
 if(ws(s,SV_CTL,2))return (int)s->error;
 if(rs(s,SV_CTL,&ctl))return (int)s->error;
 if((ctl&~4ULL)!=2)return fail(s,SV_TIMER);
 s->off_uncertain=0;return 0;
}
static int disable(PbamTimerService *s){
 uint32_t v=0;if(rd(s,D+0x100,&v))return (int)s->error;
 if(!(v&BIT))return 0;
 if(s->disable_uncertain)return fail(s,SV_CLEANUP);
 s->disable_writes++;s->disable_uncertain=1;
 if(wr(s,D+0x180,BIT))return (int)s->error;
 if(rd(s,D+0x100,&v))return (int)s->error;
 if(v&BIT)return fail(s,SV_BASELINE);
 s->disable_uncertain=0;return 0;
}
static int eoi(PbamTimerService *s){
 if(s->token!=1)return fail(s,SV_TOKEN);
 uint64_t ctl=0;uint32_t en=0;
 if(rs(s,SV_CTL,&ctl) || rd(s,D+0x100,&en))return (int)s->error;
 if((ctl&~4ULL)!=2 || (en&BIT))return fail(s,SV_CLEANUP);
 s->token=2;s->eoi_writes++;
 if(wr(s,C+0x10,20))return (int)s->error;
 s->token=0;return 0;
}
static int clear(PbamTimerService *s){
 uint64_t ctl=0;uint32_t en=0,pending=0,active=0;
 if(rs(s,SV_CTL,&ctl) || rd(s,D+0x100,&en) || rd(s,D+0x300,&active) || rd(s,D+0x200,&pending))return (int)s->error;
 if((ctl&~4ULL)!=2 || ((en|active)&BIT))return fail(s,SV_CLEANUP);
 if(!(pending&BIT))return 0;
 if(s->clear_uncertain)return fail(s,SV_CLEANUP);
 s->clear_writes++;s->clear_uncertain=1;
 if(wr(s,D+0x280,BIT))return (int)s->error;
 if(rd(s,D+0x200,&pending))return (int)s->error;
 if(pending&BIT)return fail(s,SV_CLEANUP);
 s->clear_uncertain=0;return 0;
}
static int quiet(PbamTimerService *s){
 if(off(s) || disable(s))return (int)s->error;
 if(s->token==1 && eoi(s))return (int)s->error;
 return clear(s);
}
static void cadence_copy(PbamTimerCadence *o,const PbamTimerCadence *v){
 o->hz=v->hz;o->ticks=v->ticks;o->deadline=v->deadline;o->period_100ns=v->period_100ns;
 o->last_count=v->last_count;o->deliveries=v->deliveries;
}
static int arm(PbamTimerService *s,const PbamTimerCadence *v){
 uint64_t ctl=0,compare=0;uint32_t en=0;
 if(ws(s,SV_CVAL,v->deadline))return (int)s->error;
 if(rs(s,SV_CVAL,&compare))return (int)s->error;
 if(compare!=v->deadline)return fail(s,SV_TIMER);
 s->enable_writes++;
 if(wr(s,D+0x100,BIT) || ws(s,SV_CTL,1))return (int)s->error;
 if(rs(s,SV_CTL,&ctl) || rd(s,D+0x100,&en))return (int)s->error;
 if((ctl&~4ULL)!=1 || !(en&BIT))return fail(s,SV_TIMER);
 if(PbamPriorityCheck(&s->isolation,1))return fail(s,SV_PRIORITY);
 cadence_copy(&s->cadence,v);s->running=1;s->state=SV_RUNNING;return 0;
}
int PbamTimerServiceOpen(PbamTimerService *s,const PbamTimerServiceOps *o){
 if(!s || !o || !o->gic.cpu || !o->gic.read32 || !o->gic.write32 || !o->gic.write8 ||
    !o->read_sys || !o->write_sys || !o->map || !o->hook)return SV_ARGUMENT;
 if(s->state || s->error || s->close_attempted || s->map_attempted || s->isolation.state)return SV_STATE;
 volatile unsigned char *dst=(void *)&s->ops;const unsigned char *src=(const void *)o;
 for(unsigned i=0;i<sizeof(*o);i++)dst[i]=src[i];
 s->state=SV_STARTING;
 if(safe(s) || rs(s,SV_CTL,&s->original_ctl) || rs(s,SV_CVAL,&s->original_cval))return (int)s->error;
 if((s->original_ctl!=0 && s->original_ctl!=2) || banks(s,0))return fail(s,SV_BASELINE);
 uint32_t pending=0;if(rd(s,D+0x200,&pending))return (int)s->error;
 if(pending&BIT)return fail(s,SV_BASELINE);
 s->saved=1;s->map_attempted=1;
 if(o->map(o->gic.opaque,1))return fail(s,SV_IO);
 s->map_ready=1;
 if(PbamPriorityBegin(&s->isolation,&o->gic))return fail(s,SV_PRIORITY);
 s->hook_attempted=1;
 if(o->hook(o->gic.opaque,1))return fail(s,SV_IO);
 s->hooked=1;s->state=SV_READY;return 0;
}
int PbamTimerServiceSetPeriod(PbamTimerService *s,uint64_t request){
 if(!s)return SV_ARGUMENT;
 if(s->error || s->in_irq || (s->state!=SV_READY && s->state!=SV_RUNNING))return SV_STATE;
 PbamTimerCadence prepared;uint64_t now=0;
 /* Validate an unsupported request without changing a running timer. */
 if(request && PbamTimerPrepare(PBAM_TIMER_HZ,request,0,&prepared))return SV_ARGUMENT;
 if(safe(s) || quiet(s))return (int)s->error;
 s->running=0;s->state=SV_READY;
 if(!request)return 0;
 if(rs(s,SV_CNT,&now))return (int)s->error;
 if(PbamTimerPrepare(PBAM_TIMER_HZ,request,now,&prepared))return fail(s,SV_TIMER);
 s->generation++;
 return arm(s,&prepared);
}
int PbamTimerServiceIrq(PbamTimerService *s,unsigned kind,uint64_t elr,uint64_t spsr,uint64_t *elapsed){
 if(!s || !elapsed)return SV_ARGUMENT;
 if(s->error || s->in_irq || !s->running || s->state!=SV_RUNNING)return SV_STATE;
 s->in_irq=1;s->last_elr=elr;s->last_spsr=spsr;
 /* Mu ArmEnableInterrupts opens I/F; genuine IRQ frames can carry F=0.
  * Still require EL1h, D/A masked, I unmasked, and no reserved mode bits. */
 if(kind!=1 || !elr || (elr&3) || (spsr&0x3bf)!=0x305){(void)fail(s,SV_CONTEXT);goto done;}
 if(safe(s))goto done;
 uint32_t token=0;s->iar_reads++;
 if(rd(s,C+0xc,&token))goto done;
 s->last_iar=token;
 if(token!=20){(void)fail(s,SV_TOKEN);goto done;}
 s->token=1;
 uint64_t ctl=0;
 if(rs(s,SV_CTL,&ctl))goto done;
 if(ctl!=5){(void)fail(s,SV_TIMER);goto done;}
 if(quiet(s))goto done;
 PbamTimerCadence prepared;uint64_t now=0,delta=0,periods=0;
 if(rs(s,SV_CNT,&now))goto done;
 if(PbamTimerNext(&s->cadence,now,&prepared,&delta,&periods)){(void)fail(s,SV_TIMER);goto done;}
 if(arm(s,&prepared))goto done;
 s->irqs++;*elapsed=delta;
done:
 s->in_irq=0;return (int)s->error;
}
int PbamTimerServiceClose(PbamTimerService *s){
 if(!s)return SV_ARGUMENT;
 if(s->close_attempted || s->state==SV_NEW || s->state==SV_CLOSED || s->in_irq)return SV_STATE;
 s->close_attempted=1;s->state=SV_CLOSING;
 if(safe(s))return (int)s->error;
 if(s->saved && s->map_ready){
  if(quiet(s) || banks(s,0))return fail(s,SV_CLEANUP);
  s->running=0;
 }
 if(s->isolation.state==2 && !s->isolation.finish_attempted)
  if(PbamPriorityFinish(&s->isolation))return fail(s,SV_PRIORITY);
 if(s->isolation.pmr_attempted && !(s->isolation.flags&ISO_F_FINAL_BASELINE))return fail(s,SV_PRIORITY);
 if(s->saved && s->timer_touched){
  if(s->restore_cval_attempted || s->restore_ctl_attempted)return fail(s,SV_CLEANUP);
  uint64_t ctl=0,cval=0;
  if(rs(s,SV_CVAL,&cval) || rs(s,SV_CTL,&ctl))return (int)s->error;
  if(cval!=s->original_cval){
   s->restore_cval_attempted=1;
   if(ws(s,SV_CVAL,s->original_cval))return (int)s->error;
  }
  if((ctl&~4ULL)!=s->original_ctl){
   s->restore_ctl_attempted=1;
   if(ws(s,SV_CTL,s->original_ctl))return (int)s->error;
  }
  if(rs(s,SV_CTL,&ctl) || rs(s,SV_CVAL,&cval))return (int)s->error;
  if((ctl&~4ULL)!=s->original_ctl || cval!=s->original_cval)return fail(s,SV_CLEANUP);
 }
 if(s->hooked){
  s->unhook_attempted=1;
  if(s->ops.hook(s->ops.gic.opaque,0))return fail(s,SV_IO);
  s->hooked=0;
 }
 if(s->map_attempted){
  s->map_restore_attempted=1;
  if(s->ops.map(s->ops.gic.opaque,0))return fail(s,SV_IO);
  s->map_ready=0;
 }
 s->closed=1;s->state=SV_CLOSED;return (int)s->error;
}
