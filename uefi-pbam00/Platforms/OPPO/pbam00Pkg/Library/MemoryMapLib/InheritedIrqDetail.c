/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "InheritedIrqDetail.h"
/* No MMIO/system control writes, IAR/AIAR/EOI/DIR, timer, DAIF or guard changes.
 * Read order: TYPER,11enable,11active,4pending,3priority,3target.
 * Publication after reads23/28/33. Context requirements match old observer.
 * Values are sequential/non-atomic, caller-visible and NOT security ownership. */
uint64_t PbamIrqDetailAddress(unsigned i) {
 if(i==0)return PBAM_GICD_BASE+4;
 if(i<12)return PBAM_GICD_BASE+0x100u+4u*(i-1);
 if(i<23)return PBAM_GICD_BASE+0x300u+4u*(i-12);
 static const uint32_t tail[]={0x200,0x214,0x218,0x224,0x4a8,0x4c8,0x520,0x8a8,0x8c8,0x920};
 if(i<PBAM_IRQ_DETAIL_READS)return PBAM_GICD_BASE+tail[i-23];
 return 0;
}
unsigned PbamIrqDetailRowReadCount(unsigned row){
 return row<3?23u+5u*row:0;
}
int PbamObserveIrqDetail(const PbamGicObservationContext *cpu,
 const PbamGicObservationIo *io,PbamIrqDetail *out){
 if(!out)return PBAM_GIC_OBS_INVALID;
 for(unsigned i=0;i<PBAM_IRQ_DETAIL_WORDS;i++)out->values[i]=0;
 out->reads_completed=0;out->rows_published=0;
 if(!cpu || !io || !io->read32 || !io->publish5)return PBAM_GIC_OBS_INVALID;
 if(cpu->current_el!=4 || cpu->daif!=0x3c0 ||
    (cpu->cntv_ctl!=0 && cpu->cntv_ctl!=2) || cpu->cntfrq!=19200000 ||
    (cpu->mpidr&0xff00ffffffULL))return PBAM_GIC_OBS_CONTEXT;
 if(cpu->runtime_binding_verified!=1 || cpu->device_ro_xn_identity_verified!=1)
  return PBAM_GIC_OBS_BINDING;
 static const uint32_t baseline[11]={0xff,0,0,0,0,0x400,0x100,0,0,2,0};
 for(unsigned i=0;i<PBAM_IRQ_DETAIL_READS;i++){
  uint32_t v=0;
  if(io->read32(io->context,PbamIrqDetailAddress(i),&v))return PBAM_GIC_OBS_READ;
  out->reads_completed++;
  if(i==0)out->values[0]=v;
  else if(i<12){
   uint32_t delta=v^baseline[i-1];
   if(delta)out->values[1]|=1u<<(i-1);
   out->values[2]|=delta;
  }else if(i<23){
   if(v)out->values[3]|=1u<<(i-12);
   out->values[4]|=v;
  }else out->values[i-18]=v;
  if(out->rows_published<3 && out->reads_completed==PbamIrqDetailRowReadCount(out->rows_published)){
   unsigned row=out->rows_published;
   if(io->publish5(io->context,row,out->values+row*5))return PBAM_GIC_OBS_PUBLISH;
   out->rows_published++;
  }
 }
 return PBAM_GIC_OBS_OK;
}
