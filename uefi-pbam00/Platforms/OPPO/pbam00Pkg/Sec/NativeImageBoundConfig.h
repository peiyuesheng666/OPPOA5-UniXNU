#pragma once
/* Generated in a disposable build workspace only. Never supply fallback
 * nonce/build/span values here. Full provenance is in the build sidecar. */
#ifndef PBAM_IMAGE_RESERVE
#error Explicit guarded Image reservation profile required
#endif
#include "NativeImageBoundGenerated.h"
#if !defined(PBAM_BOUND_NONCE) || !defined(PBAM_BOUND_TAG) || !defined(PBAM_BOUND_SHIM_BYTES)
#error Missing generated shared Shim SEC binding
#endif
#define PBAM_IMAGE_BUILD_EXPECTED {PBAM_BOUND_NONCE,PBAM_BOUND_TAG,PBAM_BOUND_SHIM_BYTES}
