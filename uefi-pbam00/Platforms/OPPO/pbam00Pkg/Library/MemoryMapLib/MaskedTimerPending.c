/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "MaskedTimerPending.h"
#define FLAG(o,n) ((o)->flags|=1u<<(n))
static int fail(PbamMaskedPending *o,unsigned code){
 if(!o->error)o->error=code;
 if(o->phase==4 && !o->cleanup_error)o->cleanup_error=code;
 return -1;
}
static int r32(const PbamMaskedPendingIo *io,PbamMaskedPending *o,uint64_t a,uint32_t *v){
 return io->read32(io->context,a,v)?fail(o,ROUTE_IO):0;
}
static int rs(const PbamMaskedPendingIo *io,PbamMaskedPending *o,unsigned k,uint64_t *v){
 return io->read_sys(io->context,k,v)?fail(o,ROUTE_IO):0;
}
static int ws(const PbamMaskedPendingIo *io,PbamMaskedPending *o,unsigned k,uint64_t v){
 return io->write_sys(io->context,k,v)?fail(o,ROUTE_IO):0;
}
static int counter(const PbamMaskedPendingIo *io,PbamMaskedPending *o,uint64_t *v){
 if(rs(io,o,ROUTE_CNT,v))return -1;
 if(*v<o->last_count || *v-o->start>PBAM_ROUTE_HZ/20)return fail(o,ROUTE_COUNTER);
 o->last_count=*v;return 0;
}
static int publish(const PbamMaskedPendingIo *io,PbamMaskedPending *o,unsigned row){
 uint32_t data[5];
 if(row==0){data[0]=(uint32_t)o->initial_ctl;data[1]=(uint32_t)o->initial_cval;data[2]=(uint32_t)(o->initial_cval>>32);data[3]=o->initial_pending;data[4]=o->initial_active;}
 else if(row==1){data[0]=o->assert_ticks;data[1]=o->last_pending;data[2]=o->assert_ctl;data[3]=o->before_clear_pending;data[4]=o->off_ctl;}
 else{data[0]=o->error;data[1]=o->flags;data[2]=(uint32_t)o->final_ctl;data[3]=o->last_pending;data[4]=o->clear_writes;}
 if(io->publish5(io->context,row,data))return fail(o,ROUTE_PUBLISH);
 o->published++;return 0;
}
static int reject(PbamMaskedPending *o,uint32_t key,uint32_t value){
 o->preflight_key=key;o->preflight_value=value;return fail(o,ROUTE_PREFLIGHT);
}
static int preflight(const PbamMaskedPendingIo *io,PbamMaskedPending *o){
 uint64_t daif;uint32_t v;
 if(rs(io,o,ROUTE_DAIF,&daif)||rs(io,o,ROUTE_CTL,&o->initial_ctl)||rs(io,o,ROUTE_CVAL,&o->initial_cval))return -1;
 if(daif!=0x3c0 || (o->initial_ctl!=0 && o->initial_ctl!=2))return fail(o,ROUTE_CONTEXT);
 if(r32(io,o,PBAM_GICD_BASE+4,&v))return -1;
 if(v!=0x4ea)return reject(o,(uint32_t)(PBAM_GICD_BASE+4),v);
 /* Preserve inherited SPI sources; no ownership inference or isolation needed
  * for this diagnostic which NEVER unmasks CPU IRQ or changes GIC registers. */
 static const uint32_t baseline[11]={255,0,0,0,0,1024,256,0,0,2,0};
 for(unsigned bank=0;bank<11;bank++){
  uint64_t a=PBAM_GICD_BASE+0x100+4*bank;
  if(r32(io,o,a,&o->initial_enable[bank]))return -1;
  if(o->initial_enable[bank]!=baseline[bank])return reject(o,(uint32_t)a,o->initial_enable[bank]);
 }
 if(r32(io,o,PBAM_GICD_BASE+0x200,&o->initial_pending)||r32(io,o,PBAM_GICD_BASE+0x300,&o->initial_active))return -1;
 if(o->initial_pending&PBAM_ROUTE_BIT)return reject(o,(uint32_t)(PBAM_GICD_BASE+0x200),o->initial_pending);
 if(o->initial_active&PBAM_ROUTE_BIT)return reject(o,(uint32_t)(PBAM_GICD_BASE+0x300),o->initial_active);
 if(rs(io,o,ROUTE_CNT,&o->start))return -1;
 if(o->start>(~(uint64_t)0)-PBAM_ROUTE_HZ)return fail(o,ROUTE_COUNTER);
 o->last_count=o->start;FLAG(o,0);return 0;
}
static int route(const PbamMaskedPendingIo *io,PbamMaskedPending *o){
 uint64_t ctl,now;
 /* Re-observe immediately before touching the disabled timer. */
 if(rs(io,o,ROUTE_DAIF,&now)||now!=0x3c0)return fail(o,ROUTE_CONTEXT);
 if(rs(io,o,ROUTE_CTL,&ctl)||ctl!=o->initial_ctl)return fail(o,ROUTE_CONTEXT);
 if(counter(io,o,&now))return -1;
 o->start=o->last_count=now;o->target=now+PBAM_ROUTE_HZ/1000;
 o->timer_touched=1; /* mark BEFORE uncertain first timer write */
 if(ws(io,o,ROUTE_CVAL,o->target)||ws(io,o,ROUTE_CTL,1))return -1;
 FLAG(o,1);
 for(unsigned i=0;i<100000;i++){
  o->poll_iterations++;
  if(counter(io,o,&now)||rs(io,o,ROUTE_CTL,&ctl)||r32(io,o,PBAM_GICD_BASE+0x200,&o->last_pending))return -1;
  if((ctl&~4ULL)!=1)return fail(o,ROUTE_ASSERT);
  if(o->last_pending&PBAM_ROUTE_BIT){
   /* Re-sample AFTER pending: assertion may race preceding CNT/CTL loads. */
   if(rs(io,o,ROUTE_CTL,&ctl)||counter(io,o,&now))return -1;
   if(ctl!=5 || now<o->target || now-o->start>PBAM_ROUTE_HZ/100)return fail(o,ROUTE_ASSERT);
   o->assert_ctl=(uint32_t)ctl;o->assert_ticks=(uint32_t)(now-o->start);
   FLAG(o,2);FLAG(o,8);return 0;
  }
  if(now-o->start>=PBAM_ROUTE_HZ/100)return fail(o,ROUTE_ASSERT);
 }
 return fail(o,ROUTE_ASSERT);
}
static void cleanup(const PbamMaskedPendingIo *io,PbamMaskedPending *o){
 uint64_t ctl=0,now=0,until=0,daif=0;int off=0,clear=0,restored=1;
 o->phase=4;
 if(!ws(io,o,ROUTE_CTL,2) && !rs(io,o,ROUTE_CTL,&ctl) && (ctl&~4ULL)==2){off=1;FLAG(o,3);}
 else fail(o,ROUTE_RESTORE);
 /* Pending latch removal is a separate explicit operation, not assumed
  * from disabling the timer. Sample source-off evidence before any W1C. */
 if(off){
  o->off_ctl=(uint32_t)ctl;
  /* Allow bounded natural deassert/propagation before W1C. A latched bit is
   * not itself proof of a still-high timer line. A later reassertion remains
   * a failure; never retry the pending write or declare ownership from this. */
  if(counter(io,o,&now))off=0;
  else{
   until=now+PBAM_ROUTE_HZ/500;
   for(unsigned i=0;i<100000;i++){
    if(r32(io,o,PBAM_GICD_BASE+0x200,&o->before_clear_pending)){off=0;break;}
    if(!(o->before_clear_pending&PBAM_ROUTE_BIT))break;
    if(counter(io,o,&now)){off=0;break;}
    if(now>=until)break;
   }
  }
 }
 /* Publish the assert + pre-clear evidence BEFORE the one possible GIC write.
  * A publication failure forbids W1C but still attempts timer restoration. */
 int recorded=!publish(io,o,1);
 if(off && recorded && !counter(io,o,&now)){
  if(o->before_clear_pending&PBAM_ROUTE_BIT){
   uint32_t active=0,enables=0;uint64_t mask=0,control=0;
   /* Only a successfully observed assertion gives this diagnostic provenance
    * for clearing its one previously unpending/disabled/inactive timer PPI. */
   if(!(o->flags&(1u<<2)))fail(o,ROUTE_PREFLIGHT);
   else if(rs(io,o,ROUTE_DAIF,&mask) || rs(io,o,ROUTE_CTL,&control) ||
           r32(io,o,PBAM_GICD_BASE+0x300,&active) ||
           r32(io,o,PBAM_GICD_BASE+0x100,&enables)){}
   else if(mask!=0x3c0 || (control&~4ULL)!=2 ||
           ((active|enables)&PBAM_ROUTE_BIT))fail(o,ROUTE_CONTEXT);
   else{
    o->clear_writes=1;FLAG(o,9); /* before uncertain write, no retry */
    if(io->write32(io->context,PBAM_GICD_BASE+0x280,PBAM_ROUTE_BIT))fail(o,ROUTE_IO);
   }
  }
  until=now+PBAM_ROUTE_HZ/500;
  for(unsigned i=0;i<100000;i++){
   o->clear_iterations++;
   if(r32(io,o,PBAM_GICD_BASE+0x200,&o->last_pending))break;
   if(!(o->last_pending&PBAM_ROUTE_BIT)){clear=1;FLAG(o,4);break;}
   if(counter(io,o,&now)||now>=until)break;
  }
 }
 if(!clear)fail(o,ROUTE_DEASSERT);
 /* One bounded restoration sequence, never an operation retry loop. */
 if(ws(io,o,ROUTE_CVAL,o->initial_cval))restored=0;
 if(ws(io,o,ROUTE_CTL,o->initial_ctl))restored=0;
 if(rs(io,o,ROUTE_CVAL,&o->final_cval))restored=0;
 if(rs(io,o,ROUTE_CTL,&o->final_ctl))restored=0;
 if(o->final_cval!=o->initial_cval || (o->final_ctl&~4ULL)!=o->initial_ctl)restored=0;
 if(restored)FLAG(o,5);else fail(o,ROUTE_RESTORE);
 if(!rs(io,o,ROUTE_DAIF,&daif) && daif==0x3c0)FLAG(o,6);else fail(o,ROUTE_CONTEXT);
 int enables_ok=1;
 for(unsigned bank=0;bank<11;bank++){
  uint32_t value=0;
  if(r32(io,o,PBAM_GICD_BASE+0x100+4*bank,&value)){enables_ok=0;continue;}
  uint32_t delta=value^o->initial_enable[bank];
  if(delta)o->enable_changed_banks|=1u<<bank;
  o->enable_xor_or|=delta;
 }
 if(enables_ok && !o->enable_changed_banks && !o->enable_xor_or)FLAG(o,7);else fail(o,ROUTE_RESTORE);
 /* Last pending sample is AFTER original compare/control restored. */
 if(r32(io,o,PBAM_GICD_BASE+0x200,&o->last_pending) || (o->last_pending&PBAM_ROUTE_BIT))fail(o,ROUTE_DEASSERT);
}
int PbamMaskedTimerPending(const PbamMaskedPendingContext *cpu,const PbamMaskedPendingIo *io,PbamMaskedPending *o){
 if(!o)return ROUTE_INVALID;
 volatile unsigned char *z=(void *)o;for(unsigned i=0;i<sizeof(*o);i++)z[i]=0;
 if(!cpu || !io || !io->read32 || !io->read_sys || !io->write_sys || !io->publish5 || !io->write32)return ROUTE_INVALID;
 if(cpu->current_el!=4 || cpu->daif!=0x3c0 || (cpu->cntv_ctl!=0 && cpu->cntv_ctl!=2) || cpu->cntfrq!=PBAM_ROUTE_HZ || (cpu->mpidr&0xff00ffffffULL) || cpu->runtime_binding_verified!=1 || cpu->distributor_rw_xn_identity_verified!=1 || cpu->cpu_interface_ro_xn_identity_verified!=1)return ROUTE_CONTEXT;
 o->phase=1;if(preflight(io,o))return (int)o->error;
 if(publish(io,o,0))return (int)o->error;
 o->phase=2;(void)route(io,o);
 o->phase=3; /* cleanup publishes pre-clear row after source-off sampling */
 if(o->timer_touched)cleanup(io,o);
 if(!o->error && (o->flags&~PBAM_PENDING_CLEAR_ATTEMPTED)!=PBAM_ROUTE_EXPECTED_FLAGS)fail(o,ROUTE_RESTORE);
 o->phase=5;(void)publish(io,o,2);
 return (int)o->error;
}
