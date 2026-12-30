#pragma once
#include "NativeImageHandoff.h"
/* Private same-build/run binding, not authentication or ownership. Caller
 * supplies an independently generated expectation and an accessible stable
 * BOARD_LOG prefix. No selected pstore memory is accessed by this helper. */
typedef struct { unsigned nonce,build[4],shim_bytes; } PbamImageBuild;
int PbamBindNativeImageRun(const volatile unsigned *log,Phys dt,unsigned bytes,
    Phys slot,unsigned stage,const PbamImageBuild *expected,PbamImageBinding *out);
