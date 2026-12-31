#include "gicv2_irq.h"
/* Nonsecure GICC_CTLR bit9 is EOImodeNS. Also reject bit10 to avoid
 * accidentally treating an unexpected secure-view split mode as supported.
 * Never clear either bit or change controller security state to proceed. */
enum PbamGicResult
PbamGicDispatchOwnedOne(const struct PbamGicOps *io,
 const struct PbamGicSpiOwner *owner,struct PbamGicEvent *event)
{
 uint32_t ctl,raw,id;
 enum PbamGicResult result;
 if(!io || !event || !io->read32 || !io->write32 || !io->barrier || !io->timer)
  return PBAM_GIC_BAD_ARGUMENT;
 /* Reject unusable registrations without acquiring an interrupt token. */
 if(owner && (!owner->service || owner->intid<32u || owner->intid>=1020u))
  return PBAM_GIC_BAD_ARGUMENT;
 *event=(struct PbamGicEvent){0,0,0};
 if(!io->read32(io->context,PBAM_GICC_CTLR,&ctl))return PBAM_GIC_READ_FAILED;
 if(ctl & ((1u<<9)|(1u<<10)))return PBAM_GIC_SPLIT_EOI_UNSUPPORTED;
 if(!(ctl & 1u))return PBAM_GIC_DISABLED;
 if(!io->read32(io->context,PBAM_GICC_IAR,&raw))return PBAM_GIC_READ_FAILED;
 id=raw & 0x3ffu;
 event->raw_iar=raw;event->intid=id;
 /* 1020..1023 are reserved/special acknowledgements, not active IRQs to EOI. */
 if(id>=1020u)return PBAM_GIC_SPURIOUS;
 if(id==PBAM_VIRTUAL_TIMER_INTID){
  event->timer_status=io->timer(io->context);
  result=event->timer_status ? PBAM_GIC_TIMER_FAILED : PBAM_GIC_TIMER;
 }else if(owner && id==owner->intid){
  /* Only the exact owned SPI is serviced, before source deactivation. */
  result=owner->service(owner->context) ? PBAM_GIC_SPI_FAILED : PBAM_GIC_SPI;
 }else result=PBAM_GIC_UNHANDLED;
 io->barrier(io->context);
 /* Preserve CPUID/source bits from IAR, including for an unknown SGI. */
 if(!io->write32(io->context,PBAM_GICC_EOIR,raw))return PBAM_GIC_EOI_FAILED;
 io->barrier(io->context);
 return result;
}

/* Preserve the existing adapter's API, enum values and timer/SGI policy. */
enum PbamGicResult
PbamGicDispatchOne(const struct PbamGicOps *io,struct PbamGicEvent *event)
{
 return PbamGicDispatchOwnedOne(io,0,event);
}
