#pragma once
#include "NativeImageSource.h"
/* PRIVATE PBAM00 board handoff inside the ALREADY owned BOARD_LOG page.
 * Not pstore, not a new physical mailbox, NOT authentication or ownership.
 * Nothing in production calls this header yet. The model uses explicit build
 * tags; any phone integration needs an identical generated tag in Shim/SEC.
 * nonce must also match independent same-boot trace state; tag is build binding
 * only. Trusted callers guarantee accessible log page, stable inputs, no aliases
 * and single-threaded access. Mutating DMA/writers are NOT made safe here.
 */
#define PBAM_IMAGE_HANDOFF_WORD 128u /* BOARD_LOG+0x200, not trace/splash fields */
#define PBAM_IMAGE_HANDOFF_WORDS 48u
#define PBAM_IMAGE_HANDOFF_MAGIC 0x41354948u
#define PBAM_IMAGE_HANDOFF_VERSION 1u
typedef struct { unsigned nonce,dt,dt_bytes,slot,build[4],shim_bytes; } PbamImageBinding;
typedef int (*PbamImageLogRead)(void *context,unsigned word,unsigned *value);
typedef int (*PbamImageLogWrite)(void *context,unsigned word,unsigned value);
typedef int (*PbamImageLogBarrier)(void *context);
/* Packet planning is side-effect-free. Invalid input leaves out zero. */
int PbamBuildImageHandoff(const PbamNativeImageObservation *observation,
    const PbamImageBinding *binding,unsigned out[PBAM_IMAGE_HANDOFF_WORDS]);
/* Invalidate -> barrier -> all noncommit words -> barrier -> commit -> barrier. Caller's
 * backend must bound words to this page/extension and implement cache ordering.
 * Failed callbacks are not retried; no rollback or commit durability promised.
 */
int PbamPublishImageHandoff(const PbamNativeImageObservation *observation,
    const PbamImageBinding *binding,PbamImageLogWrite write_word,
    PbamImageLogBarrier barrier,void *context);
/* Exact 2x48 bounded reads, then structural validation against independent
 * binding. Header/startup are evidence copied from observer, not re-read here.
 * Re-validating CURRENT FDT/live conflicts before HOB publication is mandatory.
 */
int PbamReadImageHandoff(const PbamImageBinding *expected,PbamImageLogRead read_word,
    void *context,PbamNativeImageObservation *out);
