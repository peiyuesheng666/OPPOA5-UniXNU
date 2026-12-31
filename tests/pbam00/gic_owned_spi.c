// SPDX-License-Identifier: BSD-2-Clause-Patent
// Production GIC core, array-backed I/O: no real IRQ ownership/delivery.
#include "../../drivers/pbam00/pexpert/arm/pbam00_irq/gicv2_irq.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
enum Step { Ctl, Iar, Timer, Spi, Barrier, Eoi };
struct Fake {
 uint32_t ctl, raw, eoi;
 unsigned calls, failAt, timers, spis, eois, barriers, n;
 int timerResult, spiResult;
 enum Step trace[12];
};
static unsigned cases;
static int step(struct Fake *f,enum Step s) {
 assert(f->n<12);f->trace[f->n++]=s;return ++f->calls!=f->failAt;
}
static int read32(void *ctx,uint32_t off,uint32_t *v) {
 struct Fake *f=ctx;
 assert(off==PBAM_GICC_CTLR || off==PBAM_GICC_IAR);
 if(!step(f,off==PBAM_GICC_CTLR?Ctl:Iar))return 0;
 *v=off==PBAM_GICC_CTLR?f->ctl:f->raw;return 1;
}
static int write32(void *ctx,uint32_t off,uint32_t v) {
 struct Fake *f=ctx;assert(off==PBAM_GICC_EOIR);
 assert(f->n && f->trace[f->n-1]==Barrier);
 if(!step(f,Eoi))return 0;
 f->eoi=v;f->eois++;return 1;
}
static void barrier(void *ctx) {
 struct Fake *f=ctx;assert(f->n<12);f->trace[f->n++]=Barrier;f->barriers++;
}
static int timer(void *ctx) {
 struct Fake *f=ctx;assert(!f->eois);f->timers++;(void)step(f,Timer);return f->timerResult;
}
static int spi(void *ctx) {
 struct Fake *f=ctx;
 assert(!f->eois && (f->raw&0x3ffu)==200u);
 f->spis++;(void)step(f,Spi);return f->spiResult;
}
static struct PbamGicOps ops(struct Fake *f) {
 return (struct PbamGicOps){f,read32,write32,barrier,timer};
}
static struct Fake fresh(uint32_t ctl,uint32_t raw) {
 struct Fake f;memset(&f,0,sizeof(f));f.ctl=ctl;f.raw=raw;f.eoi=UINT32_MAX;return f;
}
static void allIds(void) {
 for(uint32_t id=0;id<1024u;id++)for(uint32_t sender=0;sender<8u;sender++){
  uint32_t raw=id|(sender<<10);
  struct Fake f=fresh(1u,raw);struct PbamGicOps io=ops(&f);
  struct PbamGicSpiOwner owner={&f,200u,spi};struct PbamGicEvent ev;
  enum PbamGicResult r=PbamGicDispatchOwnedOne(&io,&owner,&ev);
  assert(ev.raw_iar==raw && ev.intid==id);
  assert(r==(id>=1020u?PBAM_GIC_SPURIOUS:id==20u?PBAM_GIC_TIMER:
             id==200u?PBAM_GIC_SPI:PBAM_GIC_UNHANDLED));
  assert(f.spis==(id==200u) && f.timers==(id==20u));
  assert(f.eois==(id<1020u) && f.eoi==(id<1020u?raw:UINT32_MAX));
  assert(f.barriers==(id<1020u?2u:0u));
  if(id==200u)assert(f.trace[2]==Spi && f.trace[3]==Barrier && f.trace[4]==Eoi);
  cases++;
  // The old adapter does NOT gain a handler merely from new core support.
  struct Fake old=fresh(1u,raw);struct PbamGicOps oldIo=ops(&old);
  r=PbamGicDispatchOne(&oldIo,&ev);
  assert(r==(id>=1020u?PBAM_GIC_SPURIOUS:id==20u?PBAM_GIC_TIMER:PBAM_GIC_UNHANDLED));
  assert(!old.spis && old.timers==(id==20u));
  assert(old.eoi==(id<1020u?raw:UINT32_MAX));cases++;
 }
}
static void admission(void) {
 const uint32_t invalid[]={0u,20u,31u,1020u,1023u,UINT32_MAX};
 for(unsigned i=0;i<sizeof(invalid)/sizeof(invalid[0]);i++){
  struct Fake f=fresh(1u,200u);struct PbamGicOps io=ops(&f);
  struct PbamGicSpiOwner owner={&f,invalid[i],spi};struct PbamGicEvent ev;
  assert(PbamGicDispatchOwnedOne(&io,&owner,&ev)==PBAM_GIC_BAD_ARGUMENT);
  assert(!f.n && !f.calls && !f.spis && !f.eois);cases++;
 }
 struct Fake f=fresh(1u,200u);struct PbamGicOps io=ops(&f);
 struct PbamGicSpiOwner owner={&f,200u,0};struct PbamGicEvent ev;
 assert(PbamGicDispatchOwnedOne(&io,&owner,&ev)==PBAM_GIC_BAD_ARGUMENT && !f.n);cases++;
 assert(PbamGicDispatchOwnedOne(0,0,&ev)==PBAM_GIC_BAD_ARGUMENT);cases++;
 assert(PbamGicDispatchOwnedOne(&io,0,0)==PBAM_GIC_BAD_ARGUMENT);cases++;
 io.read32=0;assert(PbamGicDispatchOwnedOne(&io,0,&ev)==PBAM_GIC_BAD_ARGUMENT);cases++;
 io=ops(&f);io.write32=0;assert(PbamGicDispatchOwnedOne(&io,0,&ev)==PBAM_GIC_BAD_ARGUMENT);cases++;
 io=ops(&f);io.barrier=0;assert(PbamGicDispatchOwnedOne(&io,0,&ev)==PBAM_GIC_BAD_ARGUMENT);cases++;
 io=ops(&f);io.timer=0;assert(PbamGicDispatchOwnedOne(&io,0,&ev)==PBAM_GIC_BAD_ARGUMENT);cases++;
}
static void faults(void) {
 const uint32_t controls[]={0u,1u<<9,1u<<10,1u|(1u<<9),1u|(1u<<10)};
 for(unsigned i=0;i<sizeof(controls)/sizeof(controls[0]);i++){
  struct Fake f=fresh(controls[i],200u);struct PbamGicOps io=ops(&f);
  struct PbamGicSpiOwner owner={&f,200u,spi};struct PbamGicEvent ev={1,1,1};
  enum PbamGicResult r=PbamGicDispatchOwnedOne(&io,&owner,&ev);
  assert(r==(controls[i]?PBAM_GIC_SPLIT_EOI_UNSUPPORTED:PBAM_GIC_DISABLED));
  assert(f.n==1u && !f.spis && !f.eois && !ev.raw_iar && !ev.intid);cases++;
 }
 for(unsigned pos=1;pos<=2u;pos++){
  struct Fake f=fresh(1u,200u);f.failAt=pos;struct PbamGicOps io=ops(&f);
  struct PbamGicSpiOwner owner={&f,200u,spi};struct PbamGicEvent ev;
  assert(PbamGicDispatchOwnedOne(&io,&owner,&ev)==PBAM_GIC_READ_FAILED);
  assert(!f.spis && !f.eois && f.calls==pos);cases++;
 }
 for(int fail=0;fail<2;fail++){
  struct Fake f=fresh(1u,200u|(7u<<10));f.spiResult=-1;
  // CTL + IAR + service + EOIR: fail exactly once, never retried.
  if(fail)f.failAt=4;
  struct PbamGicOps io=ops(&f);struct PbamGicSpiOwner owner={&f,200u,spi};
  struct PbamGicEvent ev;
  assert(PbamGicDispatchOwnedOne(&io,&owner,&ev)==(fail?PBAM_GIC_EOI_FAILED:PBAM_GIC_SPI_FAILED));
  assert(f.spis==1u && f.calls==4u && f.eois==(fail?0u:1u));
  assert(f.barriers==(fail?1u:2u));cases++;
 }
 struct Fake f=fresh(1u,200u);f.failAt=4;struct PbamGicOps io=ops(&f);
 struct PbamGicSpiOwner owner={&f,200u,spi};struct PbamGicEvent ev;
 assert(PbamGicDispatchOwnedOne(&io,&owner,&ev)==PBAM_GIC_EOI_FAILED);
 assert(f.spis==1u && !f.eois && f.calls==4u);cases++;
 f=fresh(1u,20u);f.timerResult=-1;io=ops(&f);owner.context=&f;
 assert(PbamGicDispatchOwnedOne(&io,&owner,&ev)==PBAM_GIC_TIMER_FAILED);
 assert(f.timers==1u && !f.spis && f.eoi==20u);cases++;
}
int main(void) {
 assert(PBAM_GIC_EOI_FAILED==8); // Preserve status numbers in old traces.
 allIds();admission();faults();
 printf("PASS %u owned-SPI/legacy-core cases; synthetic I/O only, no live IRQ200 or GPU execution\n",cases);
}
