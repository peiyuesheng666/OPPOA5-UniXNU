#pragma once
/* All-byte equality of the two already bounded, disjoint DT RAM buffers.
 * No MMIO/framebuffer/partition access. Never use this on device registers.
 * The board passes page-aligned destination and 8-byte-aligned original DT.
 * Compare only naturally aligned 64-bit words fully inside BOTH ranges;
 * compare every trailing byte. Misalignment falls back to byte accesses.
 * MMU-off data accesses remain volatile, with no unaligned/vector loads.
 * The result replaces ONLY CompareMem(...) != 0, not lexicographic ordering.
 * Does not skip a validation, trust a hash, change mappings or pet the guard.
 */
typedef unsigned long long PbamSecAlias64 __attribute__((may_alias));
__attribute__((noinline,optimize("O2"))) static int PbamSecDtbEqual(
 const void *first,const void *second,unsigned long long count) {
 const volatile unsigned char *a=first,*b=second;
 if(!count)return 1;
 if(!a || !b)return 0;
 if(!(((unsigned long long)a|(unsigned long long)b)&7u)) {
  while(count>=8) {
   if(*(const volatile PbamSecAlias64 *)a!=*(const volatile PbamSecAlias64 *)b)return 0;
   a+=8;b+=8;count-=8;
  }
 }
 while(count) {
  if(*a!=*b)return 0;
  a++;b++;count--;
 }
 return 1;
}
