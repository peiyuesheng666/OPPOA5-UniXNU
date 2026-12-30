/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "GicStateSnapshot.h"
/* Exact offsets independently checked against pinned Mu ArmGicLib.h.
 * PPI20 priority is lane0 at0x400+20, ICFGR1 is0xc04.
 * Read-only accesses ONLY: no IAR/AIAR, EOI/DIR, SGIR, timer, distributor,
 * security/group, priority, mask, enable or pending writes.
 * IGROUPR is only the caller-visible view; RAZ is not ownership evidence. */
uint64_t PbamGicObservationAddress(unsigned i) {
 static const uint32_t d[]={0x000,0x004,0x008,0x080,0x100,
                           0x414,0xc04,0x200,0x300};
 static const uint32_t c[]={0x0fc,0x000,0x004,0x008,0x014,0x018};
 if(i<9)return PBAM_GICD_BASE+d[i];
 if(i<15)return PBAM_GICC_BASE+c[i-9];
 return 0;
}
int PbamObserveGicState(const PbamGicObservationContext *cpu,
 const PbamGicObservationIo *io,PbamGicObservation *out) {
 if(!out)return PBAM_GIC_OBS_INVALID;
 for(unsigned i=0;i<PBAM_GIC_SNAPSHOT_WORDS;i++)out->values[i]=0;
 out->reads_completed=0;out->rows_published=0;
 if(!cpu || !io || !io->read32 || !io->publish5)return PBAM_GIC_OBS_INVALID;
 if(cpu->current_el!=4 || cpu->daif!=0x3c0 ||
    (cpu->cntv_ctl!=0 && cpu->cntv_ctl!=2) || cpu->cntfrq!=19200000 ||
    (cpu->mpidr & 0xff00ffffffULL))return PBAM_GIC_OBS_CONTEXT;
 if(cpu->runtime_binding_verified!=1 || cpu->device_ro_xn_identity_verified!=1)
  return PBAM_GIC_OBS_BINDING;
 for(unsigned i=0;i<PBAM_GIC_SNAPSHOT_WORDS;i++){
  uint32_t value=0;
  if(io->read32(io->context,PbamGicObservationAddress(i),&value))
   return PBAM_GIC_OBS_READ;
  out->values[i]=value;out->reads_completed++;
  if(i%5==4){
   unsigned row=i/5;
   if(io->publish5(io->context,row,out->values+row*5))return PBAM_GIC_OBS_PUBLISH;
   out->rows_published++;
  }
 }
 return PBAM_GIC_OBS_OK;
}
