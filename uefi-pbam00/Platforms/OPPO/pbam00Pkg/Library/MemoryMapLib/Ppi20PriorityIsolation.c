/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "Ppi20PriorityIsolation.h"
static const uint32_t enabled[11]={255,0,0,0,0,1024,256,0,0,2,0};
/* Exact priority words covering enabled SGI0..7, PPI20 and SPI170/200/289.
 * Every other priority byte is unchanged. No IGROUPR/ICFGR ownership inference.
 */
static const uint32_t offsets[6]={0x400,0x404,0x414,0x4a8,0x4c8,0x520};
static int fail(PbamPriorityIsolation *c,unsigned error,uint32_t key,uint32_t value){
 if(!c->error){c->error=error;c->failed_key=key;c->failed_value=value;}
 if(c->finish_attempted && !c->cleanup_error)c->cleanup_error=error;
 return (int)error;
}
static int cpu(PbamPriorityIsolation *c,unsigned armed){
 PbamIsoCpu v={0};
 if(c->ops.cpu(c->ops.opaque,&v))return fail(c,ISO_IO,0,0);
 if(v.current_el!=4 || v.daif!=0x3c0 || v.hz!=PBAM_ISO_HZ ||
    (v.mpidr&0xff00ffffffULL) ||
    (armed?((v.ctl&~4ULL)!=1):((v.ctl&~4ULL)!=0 && (v.ctl&~4ULL)!=2)))
  return fail(c,ISO_CONTEXT,0xffff0001u,(uint32_t)v.daif);
 return 0;
}
static int read32(PbamPriorityIsolation *c,uint64_t address,uint32_t *value){
 if(c->ops.read32(c->ops.opaque,address,value))return fail(c,ISO_IO,(uint32_t)address,0);
 c->observations++;return 0;
}
static int eq(PbamPriorityIsolation *c,uint64_t address,uint32_t expected){
 uint32_t v=0;
 if(read32(c,address,&v))return (int)c->error;
 if(v!=expected)return fail(c,ISO_BASELINE,(uint32_t)address,v);
 return 0;
}
static int banks(PbamPriorityIsolation *c,unsigned armed){
 for(unsigned i=0;i<11;i++){
  if(eq(c,PBAM_ISO_D+0x100+4*i,enabled[i]|((armed && i==0)?PBAM_ISO_BIT:0)))return (int)c->error;
  if(eq(c,PBAM_ISO_D+0x300+4*i,0))return (int)c->error;
 }
 return 0;
}
static int priorities(PbamPriorityIsolation *c,unsigned isolated){
 for(unsigned i=0;i<6;i++){
  uint32_t expected=c->priority_words[i];
  if(isolated && i==2)expected=(expected&~255u)|PBAM_ISO_PRIORITY;
  if(eq(c,PBAM_ISO_D+offsets[i],expected))return (int)c->error;
 }
 return 0;
}
static int invariant(PbamPriorityIsolation *c,unsigned armed,unsigned isolated){
 uint32_t pending=0,hppir=0;
 if(cpu(c,armed) || banks(c,armed) || priorities(c,isolated) ||
    eq(c,PBAM_ISO_D,1) || eq(c,PBAM_ISO_D+4,0x4ea) ||
    eq(c,PBAM_ISO_D+8,0x1070) || eq(c,PBAM_ISO_C,1) ||
    eq(c,PBAM_ISO_C+4,isolated?PBAM_ISO_PMR:c->original_pmr) ||
    eq(c,PBAM_ISO_C+8,3) || eq(c,PBAM_ISO_C+0x14,0xf0) ||
    eq(c,PBAM_ISO_C+0xfc,0x20070) ||
    read32(c,PBAM_ISO_D+0x200,&pending) || read32(c,PBAM_ISO_C+0x18,&hppir))return (int)c->error;
 if((!armed && (pending&PBAM_ISO_BIT)) || (hppir!=1023 && !(armed && hppir==20)))
  return fail(c,ISO_ISOLATION,(uint32_t)(PBAM_ISO_C+0x18),hppir);
 return 0;
}
int PbamPriorityFinish(PbamPriorityIsolation *c){
 if(!c || !c->ops.cpu || !c->ops.read32 || !c->ops.write32 || !c->ops.write8)return ISO_INVALID;
 if(c->finish_attempted || (c->state!=1 && c->state!=2))return ISO_STATE;
 c->finish_attempted=1;c->state=3;
 /* Do not change an active/unknown PPI's priority. No retry or attempt to fix
  * enables/active/pending here; those belong to caller's owned IRQ lifecycle.
  * PMR restoration can expose pending unknown IRQ only if someone unmasks I;
  * CPU invariant requires I masked and remains so throughout this library.
  */
 uint32_t enable=0,active=0,pending=0;
 if(cpu(c,0) || read32(c,PBAM_ISO_D+0x100,&enable) ||
    read32(c,PBAM_ISO_D+0x300,&active) || read32(c,PBAM_ISO_D+0x200,&pending))return fail(c,ISO_CLEANUP,0,0);
 if((enable|active|pending)&PBAM_ISO_BIT)return fail(c,ISO_CLEANUP,(uint32_t)(PBAM_ISO_D+0x100),enable);
 if(c->priority_attempted){
  c->priority_restore_attempted=1;
  if(c->ops.write8(c->ops.opaque,PBAM_ISO_D+0x414,(uint8_t)c->priority_words[2]))(void)fail(c,ISO_IO,(uint32_t)(PBAM_ISO_D+0x414),0);
  else if(!eq(c,PBAM_ISO_D+0x414,c->priority_words[2]))c->flags|=ISO_F_PRIORITY_RESTORED;
 }
 if(c->pmr_attempted){
  /* Recheck CPU after uncertain prior callback before the distinct restore. */
  if(cpu(c,0))return fail(c,ISO_CLEANUP,0,0);
  c->pmr_restore_attempted=1;
  if(c->ops.write32(c->ops.opaque,PBAM_ISO_C+4,c->original_pmr))(void)fail(c,ISO_IO,(uint32_t)(PBAM_ISO_C+4),0);
  else if(!eq(c,PBAM_ISO_C+4,c->original_pmr))c->flags|=ISO_F_PMR_RESTORED;
 }
 /* An inherited source may now legitimately be pending under original PMR.
  * Final baseline verification does not acknowledge it or require HPPIR1023.
  */
 if(!cpu(c,0) && !banks(c,0) && !priorities(c,0) &&
    !eq(c,PBAM_ISO_C+4,c->original_pmr) && !eq(c,PBAM_ISO_C,1) && !eq(c,PBAM_ISO_C+8,3))
  c->flags|=ISO_F_FINAL_BASELINE;
 if(!(c->flags&ISO_F_FINAL_BASELINE) ||
    (c->priority_attempted && !(c->flags&ISO_F_PRIORITY_RESTORED)) ||
    (c->pmr_attempted && !(c->flags&ISO_F_PMR_RESTORED)))
  (void)fail(c,ISO_CLEANUP,0,0);
 return c->cleanup_error?(int)c->cleanup_error:0;
}
int PbamPriorityCheck(PbamPriorityIsolation *c,unsigned armed){
 if(!c || armed>1)return ISO_INVALID;
 if(c->state!=2 || c->finish_attempted || c->error)return ISO_STATE;
 if(invariant(c,armed,1))return (int)c->error;
 c->flags|=ISO_F_VERIFIED;return 0;
}
int PbamPriorityBegin(PbamPriorityIsolation *c,const PbamIsoOps *ops){
 if(!c || !ops || !ops->cpu || !ops->read32 || !ops->write32 || !ops->write8)return ISO_INVALID;
 /* Caller must allocate zeroed single-use state; do not erase evidence on a
  * second Begin. Native wrapper additionally owns an independent attempt bit.
  */
 if(c->state || c->error || c->pmr_attempted || c->priority_attempted || c->finish_attempted)return ISO_STATE;
 c->ops=*ops;c->state=1;c->original_pmr=0xf0;
 for(unsigned i=0;i<6;i++)c->priority_words[i]=0xa0a0a0a0;
 if(invariant(c,0,0))goto refused;
 c->flags|=ISO_F_BASELINE;
 /* Lower PMR first: this only narrows delivery, never broadens permissions.
  * Exact readback mismatch refuses, no alternative priority/security values.
  */
 if(cpu(c,0))goto refused;
 c->pmr_attempted=1;
 if(c->ops.write32(c->ops.opaque,PBAM_ISO_C+4,PBAM_ISO_PMR)){
  (void)fail(c,ISO_IO,(uint32_t)(PBAM_ISO_C+4),PBAM_ISO_PMR);goto restore;
 }
 if(eq(c,PBAM_ISO_C+4,PBAM_ISO_PMR))goto restore;
 c->flags|=ISO_F_PMR;
 if(cpu(c,0) || banks(c,0) || priorities(c,0))goto restore;
 c->priority_attempted=1;
 if(c->ops.write8(c->ops.opaque,PBAM_ISO_D+0x414,PBAM_ISO_PRIORITY)){
  (void)fail(c,ISO_IO,(uint32_t)(PBAM_ISO_D+0x414),PBAM_ISO_PRIORITY);goto restore;
 }
 if(eq(c,PBAM_ISO_D+0x414,0xa0a0a080u))goto restore;
 c->flags|=ISO_F_PRIORITY;c->state=2;
 if(PbamPriorityCheck(c,0))goto restore;
 return 0;
restore:
 (void)PbamPriorityFinish(c);return (int)c->error;
refused:
 c->state=3;return (int)c->error;
}
