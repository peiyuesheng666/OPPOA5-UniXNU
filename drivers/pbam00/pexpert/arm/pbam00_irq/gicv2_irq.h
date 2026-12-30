/* PBAM00 single-CPU IRQ dispatch core. Not a controller initializer.
 * No security/group/enable/priority configuration is written here.
 * Integration must prove a nonsecure GICv2 CPU-interface mapping, masked IRQ
 * entry, initialized timer callback, and non-split EOI mode before use. */
#ifndef PBAM00_GICV2_IRQ_H
#define PBAM00_GICV2_IRQ_H
#include <stdint.h>
#define PBAM_GICC_CTLR 0x00u
#define PBAM_GICC_IAR 0x0cu
#define PBAM_GICC_EOIR 0x10u
#define PBAM_VIRTUAL_TIMER_INTID 20u
struct PbamGicOps {
 void *context;
 int (*read32)(void *,uint32_t offset,uint32_t *value);
 int (*write32)(void *,uint32_t offset,uint32_t value);
 void (*barrier)(void *); /* Completion ordering, not just a compiler fence. */
 int (*timer)(void *); /* Must service/reprogram timer before returning. */
};
struct PbamGicEvent { uint32_t raw_iar,intid; int timer_status; };
enum PbamGicResult {
 PBAM_GIC_TIMER=0, PBAM_GIC_SPURIOUS, PBAM_GIC_UNHANDLED,
 PBAM_GIC_BAD_ARGUMENT, PBAM_GIC_READ_FAILED, PBAM_GIC_DISABLED,
 PBAM_GIC_SPLIT_EOI_UNSUPPORTED, PBAM_GIC_TIMER_FAILED,
 PBAM_GIC_EOI_FAILED
};
/* One IRQ per entry, no polling loop. Out is diagnostic, not an enable token.
 * read32 failure must mean no usable IAR token is available; write failures
 * are never blindly retried. Unhandled IRQ must fail-stop at the caller after
 * EOIR: its source has not been quiesced and can reassert immediately.
 * No recursive/concurrent calls on a CPU interface; caller holds IRQ masking.
 */
enum PbamGicResult PbamGicDispatchOne(const struct PbamGicOps *,struct PbamGicEvent *);
#endif
