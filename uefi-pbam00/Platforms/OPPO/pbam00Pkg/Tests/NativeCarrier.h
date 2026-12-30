/* Local experimental container contract. Not an upstream ABI or phone owner proof. */
#pragma once
#define PBAM_NATIVE_SHIM_RVA 0x1d33000ULL
#define PBAM_NATIVE_STARTUP 0x1780000ULL
#define PBAM_NATIVE_FOOTPRINT 0x1ebb000ULL
#define PBAM_NATIVE_FAT_RVA 0x2000ULL
#define PBAM_NATIVE_FAT_BYTES 0x1000000ULL
#define PBAM_NATIVE_MAGIC 0x3154414e4d414250ULL
#define PBAM_NATIVE_LOG 0x200e0180ULL
#ifndef __ASSEMBLER__
typedef struct {unsigned long long magic,image,loaded,footprint,shim,stack,fat,bytes,entry,dt;} PbamNativeCarrier;
#endif
