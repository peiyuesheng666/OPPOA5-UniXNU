#pragma once
#include "Handoff.h"
/* Local PBAM00/A35 raw-native source diagnostic, NOT an upstream protocol.
 * Caller provides stable accessible FDT, actual ADR linker bounds, and EVERY
 * other live allocation/DMA span (not the Shim contained in Image). Source
 * memory is never inferred exclusively owned from these disjointness checks.
 * No MMIO, physical dereference, mapping, allocation or reservation in this API.
 * Inputs/outputs must not alias and must remain stable through the callbacks.
 */
#define PBAM_IMAGE_SHIM_RVA 0x1d33000ULL
#define PBAM_IMAGE_STARTUP_RVA 0x1780000ULL
#define PBAM_IMAGE_DECLARED_BYTES 0x1ebb000ULL
#define PBAM_IMAGE_STARTUP_B (0x14000000u | ((PBAM_IMAGE_SHIM_RVA-PBAM_IMAGE_STARTUP_RVA)>>2))
typedef struct {
    Span image, shim;
    unsigned handoff_checked;
    enum PbamResult handoff_result;
} PbamNativeImagePlan;
enum PbamNativeImageResult {
    PBAM_IMAGE_OK, PBAM_IMAGE_ARGUMENT, PBAM_IMAGE_RANGE,
    PBAM_IMAGE_HANDOFF, PBAM_IMAGE_READ, PBAM_IMAGE_HEADER, PBAM_IMAGE_STARTUP
};
typedef int (*PbamImageReadWord)(void *context, Phys address, unsigned *value);
typedef struct {
    PbamNativeImagePlan plan;
    unsigned header[16], startup_instruction, words_read;
    unsigned header_matched, startup_matched;
} PbamNativeImageObservation;
/* No image-source reads. On refusal, image/shim remain zero. Handoff status is
 * meaningful only when handoff_checked is set. Known conservative LK heap and
 * scratch envelopes are always excluded, in addition to supplied live spans.
 * This does not enumerate all LK/DMA owners or prove a complete loaded Image.
 */
enum PbamNativeImageResult PbamPlanNativeImageSource(const void *dt,unsigned length,
    Phys fdt_phys,Phys shim_start,Phys stack_top,const Span *other_live,unsigned count,
    PbamNativeImagePlan *out);
/* Calls the complete planner BEFORE any reader invocation, then at most 17
 * aligned 32-bit reads: Image[0..64), then startup[0..4). Bad header stops before
 * startup. A failed read is not retried. Partial evidence is retained with
 * words_read; matched flags only refer to fully completed validation.
 */
enum PbamNativeImageResult PbamObserveNativeImageSource(const void *dt,unsigned length,
    Phys fdt_phys,Phys shim_start,Phys stack_top,const Span *other_live,unsigned count,
    PbamImageReadWord read_word,void *context,PbamNativeImageObservation *out);
int PbamNativeImageReadAddress(const PbamNativeImagePlan *plan,Phys address);

/* Structural consistency only, not provenance or an ownership credential. */
int PbamNativeImageObservationValid(const PbamNativeImageObservation *observation);
