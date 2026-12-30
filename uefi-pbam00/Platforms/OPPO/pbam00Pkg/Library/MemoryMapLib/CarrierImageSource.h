/* EXPERIMENTAL EXPANDED CARRIER PROFILE v2; never selected by default.
 * Separate from fixed stock-size native source; no ownership/copy/DMA proof. */
#pragma once
#include "Handoff.h"
/* Local PBAM00/A35 raw-native source diagnostic, NOT an upstream protocol.
 * Caller provides stable accessible FDT, actual ADR linker bounds, and EVERY
 * other live allocation/DMA span (not the Shim contained in Image). Source
 * memory is never inferred exclusively owned from these disjointness checks.
 * No MMIO, physical dereference, mapping, allocation or reservation in this API.
 * Inputs/outputs must not alias and must remain stable through the callbacks.
 */
#define PBAM_CARRIER_IMAGE_SHIM_RVA 0x1d33000ULL
#define PBAM_CARRIER_IMAGE_MAX_SHIM_BYTES 0x188000ULL
#define PBAM_CARRIER_IMAGE_STARTUP_RVA 0x1780000ULL
#define PBAM_CARRIER_IMAGE_DECLARED_BYTES 0x3380000ULL
#define PBAM_CARRIER_IMAGE_STARTUP_B (0x14000000u | ((PBAM_CARRIER_IMAGE_SHIM_RVA-PBAM_CARRIER_IMAGE_STARTUP_RVA)>>2))
typedef struct {
    Span image, shim;
    unsigned handoff_checked;
    enum PbamResult handoff_result;
} PbamCarrierImagePlan;
enum PbamCarrierImageResult {
    PBAM_CARRIER_IMAGE_OK, PBAM_CARRIER_IMAGE_ARGUMENT, PBAM_CARRIER_IMAGE_RANGE,
    PBAM_CARRIER_IMAGE_HANDOFF, PBAM_CARRIER_IMAGE_READ, PBAM_CARRIER_IMAGE_HEADER, PBAM_CARRIER_IMAGE_STARTUP
};
typedef int (*PbamCarrierReadWord)(void *context, Phys address, unsigned *value);
typedef struct {
    PbamCarrierImagePlan plan;
    unsigned header[16], startup_instruction, words_read;
    unsigned header_matched, startup_matched;
} PbamCarrierImageObservation;
/* No image-source reads. On refusal, image/shim remain zero. Handoff status is
 * meaningful only when handoff_checked is set. Known conservative LK heap and
 * scratch envelopes are always excluded, in addition to supplied live spans.
 * This does not enumerate all LK/DMA owners or prove a complete loaded Image.
 */
enum PbamCarrierImageResult PbamPlanCarrierImageSource(const void *dt,unsigned length,
    Phys fdt_phys,Phys shim_start,Phys stack_top,const Span *other_live,unsigned count,
    PbamCarrierImagePlan *out);
/* Calls the complete planner BEFORE any reader invocation, then at most 17
 * aligned 32-bit reads: Image[0..64), then startup[0..4). Bad header stops before
 * startup. A failed read is not retried. Partial evidence is retained with
 * words_read; matched flags only refer to fully completed validation.
 */
enum PbamCarrierImageResult PbamObserveCarrierImageSource(const void *dt,unsigned length,
    Phys fdt_phys,Phys shim_start,Phys stack_top,const Span *other_live,unsigned count,
    PbamCarrierReadWord read_word,void *context,PbamCarrierImageObservation *out);
int PbamCarrierImageReadAddress(const PbamCarrierImagePlan *plan,Phys address);

/* Structural consistency only, not provenance or an ownership credential. */
int PbamCarrierImageObservationValid(const PbamCarrierImageObservation *observation);
