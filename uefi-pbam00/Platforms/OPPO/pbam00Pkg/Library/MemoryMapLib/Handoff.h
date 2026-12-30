#pragma once
typedef unsigned long long Phys;
typedef struct { Phys base, end; } Span;
int PbamCandidateFits(Phys, Phys, const Span *, unsigned, const Span *, unsigned);

enum PbamResult { PBAM_OK, PBAM_FDT, PBAM_BOARD, PBAM_BANKS, PBAM_RESERVED,
                  PBAM_INITRD, PBAM_LIVE, PBAM_CONFLICT, PBAM_BAD_FV, PBAM_RAM_TEST };
/* fdt_phys is the physical address of the original tree, not a host pointer.
 * live must include the running loader, stack, and other firmware allocations. */
enum PbamResult PbamCheckHandoff(const void *dt, unsigned length, Phys fdt_phys,
                                 const Span *live, unsigned count, Phys base, Phys size);
