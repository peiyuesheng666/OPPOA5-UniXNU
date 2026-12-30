/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "InheritedSpiInventory.h"
/* Nondestructive reads only. Never access GICC_IAR/AIAR or issue ANY MMIO,
 * timer, group, enable, pending, priority, target, EOI or guard writes.
 * Sequential sampling while DAIF.I remains masked; not an atomic snapshot.
 * No filtering/rejection on nonzero data: observe ALL enable banks even if
 * an earlier bank contains inherited SPIs. No interpretation of RAZ as owner. */
uint64_t PbamInheritedSpiAddress(unsigned i) {
 if(i<PBAM_SPI_INVENTORY_BANKS)return PBAM_GICD_BASE+0x100u+4u*i;
 static const uint32_t tail[]={0x214u,0x314u,0x4a8u,0x8a8u};
 if(i<PBAM_SPI_INVENTORY_WORDS)return PBAM_GICD_BASE+tail[i-PBAM_SPI_INVENTORY_BANKS];
 return 0;
}
int PbamObserveInheritedSpi(const PbamGicObservationContext *cpu,
 const PbamGicObservationIo *io,PbamGicObservation *out) {
 if(!out)return PBAM_GIC_OBS_INVALID;
 for(unsigned i=0;i<PBAM_SPI_INVENTORY_WORDS;i++)out->values[i]=0;
 out->reads_completed=0;out->rows_published=0;
 if(!cpu || !io || !io->read32 || !io->publish5)return PBAM_GIC_OBS_INVALID;
 if(cpu->current_el!=4 || cpu->daif!=0x3c0 ||
    (cpu->cntv_ctl!=0 && cpu->cntv_ctl!=2) || cpu->cntfrq!=19200000 ||
    (cpu->mpidr & 0xff00ffffffULL))return PBAM_GIC_OBS_CONTEXT;
 if(cpu->runtime_binding_verified!=1 || cpu->device_ro_xn_identity_verified!=1)
  return PBAM_GIC_OBS_BINDING;
 for(unsigned i=0;i<PBAM_SPI_INVENTORY_WORDS;i++){
  uint32_t value=0;
  if(io->read32(io->context,PbamInheritedSpiAddress(i),&value))return PBAM_GIC_OBS_READ;
  out->values[i]=value;out->reads_completed++;
  if(i%5==4){
   unsigned row=i/5;
   if(io->publish5(io->context,row,out->values+row*5))return PBAM_GIC_OBS_PUBLISH;
   out->rows_published++;
  }
 }
 return PBAM_GIC_OBS_OK;
}
