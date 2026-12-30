/* EXPERIMENTAL EXPANDED CARRIER PROFILE v2; never selected by default.
 * Separate from fixed stock-size native source; no ownership/copy/DMA proof. */
#pragma once
#include "CarrierImageSource.h"
#include "NativeImageHandoff.h" /* shared binding/callback types ONLY */
/* PRIVATE PBAM00 board handoff inside the ALREADY owned BOARD_LOG page.
 * Not pstore, not a new physical mailbox, NOT authentication or ownership.
 * Nothing in production calls this header yet. The model uses explicit build
 * tags; any phone integration needs an identical generated tag in Shim/SEC.
 * nonce must also match independent same-boot trace state; tag is build binding
 * only. Trusted callers guarantee accessible log page, stable inputs, no aliases
 * and single-threaded access. Mutating DMA/writers are NOT made safe here.
 */
#define PBAM_CARRIER_IMAGE_HANDOFF_WORD 128u /* BOARD_LOG+0x200, not trace/splash fields */
#define PBAM_CARRIER_IMAGE_HANDOFF_WORDS 48u
#define PBAM_CARRIER_IMAGE_HANDOFF_MAGIC 0x41354348u
#define PBAM_CARRIER_IMAGE_HANDOFF_VERSION 2u
/* The packet survives ordinary log phase advancement. Publication and
 * consumption have independent phase requirements; the immutable packet
 * still binds the same nonce/build/FDT/slot/shim size. Do NOT freeze log[5]
 * at guard-armed: real Shim finishes FV copy and real SEC re-publishes F1.
 * The consumer must never accept the pre-FV publication phase as completion.
 */
#define PBAM_CARRIER_IMAGE_PUBLISH_STAGE 0x41354732u
#define PBAM_CARRIER_IMAGE_CONSUME_STAGE 0x41354631u
/* Packet planning is side-effect-free. Invalid input leaves out zero. */
int PbamBuildCarrierHandoff(const PbamCarrierImageObservation *observation,
    const PbamImageBinding *binding,unsigned out[PBAM_CARRIER_IMAGE_HANDOFF_WORDS]);
/* Invalidate -> barrier -> all noncommit words -> barrier -> commit -> barrier. Caller's
 * backend must bound words to this page/extension and implement cache ordering.
 * Failed callbacks are not retried; no rollback or commit durability promised.
 */
int PbamPublishCarrierHandoff(const PbamCarrierImageObservation *observation,
    const PbamImageBinding *binding,PbamImageLogWrite write_word,
    PbamImageLogBarrier barrier,void *context);
/* Exact 2x48 bounded reads, then structural validation against independent
 * binding. Header/startup are evidence copied from observer, not re-read here.
 * Re-validating CURRENT FDT/live conflicts before HOB publication is mandatory.
 */
int PbamReadCarrierHandoff(const PbamImageBinding *expected,PbamImageLogRead read_word,
    void *context,PbamCarrierImageObservation *out);
