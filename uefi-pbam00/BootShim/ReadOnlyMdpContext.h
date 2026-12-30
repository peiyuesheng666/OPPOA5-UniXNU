#pragma once
/* Selected nonsecure MDP context diagnostic only. No MMIO implementation,
 * configuration write, table dereference, translation proof or pixel access.
 * Reruns the full stream selector; prior-boot route data is never authority.
 */
#include "ReadOnlyMdpSmmu.h"
typedef struct {
 PbamMdpSmmuSample route;
 unsigned route_completed,selected,valid,stable,recheck_complete;
 unsigned words[12];
} PbamMdpContextSample;
static int PbamMdpContextReadAddress(unsigned long long a) {
 if (PbamMdpSmmuReadAddress(a)) return 1;
 if (a==0x1e01054ULL || a==0x1e01854ULL) return 1;
 static const unsigned offsets[]={0,0x10,0x20,0x24,0x28,0x2c,0x30,0x34,0x38,0x3c};
 for (unsigned i=0;i<10;i++) if (a==0x1e35000ULL+offsets[i]) return 1;
 return 0;
}
__attribute__((noinline)) static int PbamMdpContextSnapshot(const void *dt,unsigned length,
                         PbamSmmuRead32 rd,void *context,PbamMdpContextSample *out) {
 if (!out) return 0;
 *out=(PbamMdpContextSample){0};
 if (!rd) return 0;
 int completed=PbamMdpSmmuSnapshot(dt,length,rd,context,&out->route);
 out->route_completed=(unsigned)completed;
 if (!completed) return 0;
 const PbamMdpSmmuSample *s=&out->route;
 // Pin observed hardware layout and selected nonsecure stream exactly.
 // Any drift is raw route evidence only; never read an alternative CB.
 if (!s->scan_complete || !s->layout_supported || s->id0!=0x7c017e7au ||
     s->id1!=0x4000001eu || s->cr0!=0x200406u || s->matches!=1 ||
     s->stored!=1 || s->match[0].index!=38 || s->match[0].smr!=0x80000c00u ||
     s->match[0].s2cr!=0x30000015u) return 1;
 out->selected=1;
 static const unsigned long long addresses[]={
  0x1e01054ULL,0x1e01854ULL,0x1e35000ULL,0x1e35010ULL,
  0x1e35020ULL,0x1e35024ULL,0x1e35028ULL,0x1e3502cULL,
  0x1e35030ULL,0x1e35034ULL,0x1e35038ULL,0x1e3503cULL};
 for (unsigned i=0;i<12;i++) {
  if (!rd(context,addresses[i],&out->words[i])) return 0;
  out->valid|=1u<<i;
 }
 // Second complete read pass detects torn or changing configuration without
 // any ATOS command, barriers requiring a write, or control-register mutation.
 for (unsigned i=0;i<12;i++) {
  unsigned value;
  if (!rd(context,addresses[i],&value)) return 0;
  if (value==out->words[i]) out->stable|=1u<<i;
 }
 out->recheck_complete=1;
 return 1;
}
