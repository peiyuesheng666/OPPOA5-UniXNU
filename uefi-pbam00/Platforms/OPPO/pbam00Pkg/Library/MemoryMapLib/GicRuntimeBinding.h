/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <stdint.h>
/* Deliberately exact PBAM00/18031 observation binding, not a general DT parser.
 * No MMIO or mappings are performed. Caller supplies immutable, normal-RAM,
 * 8-byte-aligned copied FDT storage of at least available bytes. Input/output
 * must not alias. Success is NOT evidence of interrupt security ownership or
 * permission to change interrupt/timer state. No production caller yet. */
#define PBAM_GIC_FDT_MAX_BYTES 0x100000u
#define PBAM_GIC_FDT_MAX_NODES 8192u
typedef struct {
 uint64_t distributor_base,cpu_interface_base;
 uint32_t page_bytes,board_id,frequency,virtual_ppi,trigger;
 uint32_t gic_phandle,mpm_phandle;
 int gic_node,mpm_node,timer_node;
} PbamGicRuntimeBinding;
enum { PBAM_GIC_BIND_OK=0,PBAM_GIC_BIND_INVALID=1,PBAM_GIC_BIND_BOUNDS=2,
 PBAM_GIC_BIND_FDT=3,PBAM_GIC_BIND_BOARD=4,PBAM_GIC_BIND_BUS=5,
 PBAM_GIC_BIND_TOPOLOGY=6,PBAM_GIC_BIND_TIMER=7 };
int PbamValidateGicRuntimeBinding(const void *,unsigned,PbamGicRuntimeBinding *);
