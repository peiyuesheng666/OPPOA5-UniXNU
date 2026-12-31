// SPDX-License-Identifier: BSD-2-Clause-Patent
// Unmodified production io_map C branches, host allocation stubs; not MMIO.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <pthread.h>
#include <sched.h>
typedef uintptr_t vm_offset_t;
typedef uintptr_t vm_map_offset_t;
typedef uintptr_t vm_size_t;
typedef uintptr_t vm_prot_t;
typedef uintptr_t kma_flags_t;
static uintptr_t page_bytes=4096;
#define PAGE_SIZE page_bytes
#define PAGE_MASK (page_bytes-1u)
#define trunc_page(x) ((x)&~PAGE_MASK)
#define round_page(x) (((x)+PAGE_MASK)&~PAGE_MASK)
#ifndef PBAM_APCS_NONBOARD
#define ARM64_BOARD_CONFIG_PBAM00 1
#endif
#define VM_WIMG_IO 1u
#define VM_WIMG_WCOMB 2u
#define VM_PROT_DEFAULT 3u
#define VM_PROT_READ 1u
#define PMAP_MAP_BD_WCOMB 1u
#define KMA_NOFAIL 1u
#define KMA_PAGEABLE 2u
#define KMA_DATA 4u
#define KMA_PERMANENT 8u
#define VM_KERN_MEMORY_IOKIT 1u
#define KASAN 0
#define STARTUP_SUB_KMEM 100u
static unsigned startup_phase;
static void *kernel_map=(void *)1,*io_submap=(void *)2;
static vm_offset_t virtual_space_start;
static unsigned allocs, map_calls, bd_calls, wcomb_calls, calls, cases;
static uintptr_t last_phys,last_end,last_va,last_flags,last_prot;
static kma_flags_t last_kma;
static bool reenter,zero_va,misaligned_va;
static unsigned block_mapper,entered_mapper,release_mapper;
vm_offset_t io_map(vm_map_offset_t,vm_size_t,unsigned,vm_prot_t,bool);
int pbam_apcs_shared_mapping(vm_offset_t *,vm_size_t *);
static void observe(vm_offset_t va,vm_map_offset_t pa,vm_map_offset_t end,vm_prot_t p,unsigned f) {
 ++calls;last_va=va;last_phys=pa;last_end=end;last_prot=p;last_flags=f;
}
static void pmap_map_bd(vm_offset_t va,vm_map_offset_t pa,vm_map_offset_t end,vm_prot_t p) {
 ++bd_calls;observe(va,pa,end,p,VM_WIMG_IO);
}
static void pmap_map_bd_with_options(vm_offset_t va,vm_map_offset_t pa,vm_map_offset_t end,vm_prot_t p,unsigned options) {
 assert(options==PMAP_MAP_BD_WCOMB);++wcomb_calls;observe(va,pa,end,p,VM_WIMG_WCOMB);
}
static void pmap_map(vm_offset_t va,vm_map_offset_t pa,vm_map_offset_t end,vm_prot_t p,unsigned f) {
 ++map_calls;observe(va,pa,end,p,f);
}
static void kmem_alloc(void *map,vm_offset_t *out,vm_size_t bytes,kma_flags_t flags,unsigned tag) {
 assert(tag==VM_KERN_MEMORY_IOKIT);
 assert((flags & (KMA_NOFAIL|KMA_PAGEABLE))==(KMA_NOFAIL|KMA_PAGEABLE));
 assert(map==((flags & KMA_DATA)?kernel_map:io_submap));
 ++allocs;last_kma=flags;
 if(reenter) {
  // A real mapper in progress must not wait or start a second allocation.
  assert(io_map(0xb011008,4,VM_WIMG_IO,VM_PROT_DEFAULT,false)==0);
  vm_offset_t va=99;vm_size_t n=99;
  assert(!pbam_apcs_shared_mapping(&va,&n)&&!va&&!n);
 }
 if(__atomic_load_n(&block_mapper,__ATOMIC_ACQUIRE)) {
  __atomic_store_n(&entered_mapper,1u,__ATOMIC_RELEASE);
  while(!__atomic_load_n(&release_mapper,__ATOMIC_ACQUIRE)) sched_yield();
 }
 *out=zero_va?0:virtual_space_start;
 if(misaligned_va)*out+=4;
 virtual_space_start+=bytes;
}
#include "production-apcs-map.inc"
#if defined(PBAM_APCS_BASELINE) || defined(PBAM_APCS_NONBOARD)
// Missing inspection API only; the original io_map body above is unchanged.
int pbam_apcs_shared_mapping(vm_offset_t *va,vm_size_t *bytes) {
 if(va)*va=0;if(bytes)*bytes=0;return 0;
}
#endif
static void reset(unsigned phase,unsigned page) {
 startup_phase=phase;page_bytes=page;
 virtual_space_start=(uintptr_t)0xfffffff100000000ULL;
 allocs=map_calls=bd_calls=wcomb_calls=calls=0;
 last_phys=last_end=last_va=last_flags=last_prot=last_kma=0;
 reenter=zero_va=misaligned_va=false;
 block_mapper=entered_mapper=release_mapper=0;
#if !defined(PBAM_APCS_BASELINE) && !defined(PBAM_APCS_NONBOARD)
 pbam_apcs_mapping_state=0;pbam_apcs_mapping_address=0;
#endif
}
static void serial_mapping(unsigned phase) {
 reset(phase,4096);
 vm_offset_t clock=io_map(0xb011000,4096,VM_WIMG_IO,VM_PROT_DEFAULT,false);
 vm_offset_t notify=io_map(0xb011008,4,VM_WIMG_IO,VM_PROT_DEFAULT,false);
 assert(clock&&notify==clock+8);
 assert(calls==1); // Old core creates two aliases, not a shared mapping.
 assert(allocs==(phase>=STARTUP_SUB_KMEM?1u:0u));
 assert(last_phys==0xb011000&&last_end==0xb012000);
 assert(last_flags==VM_WIMG_IO&&last_prot==VM_PROT_DEFAULT);
 vm_offset_t saved_va=0;vm_size_t saved_bytes=0;
 assert(pbam_apcs_shared_mapping(&saved_va,&saved_bytes));
 assert(saved_va==clock&&saved_bytes==4096);
 for(unsigned offset=0;offset<4096;++offset) {
  assert(io_map(0xb011000+offset,1,VM_WIMG_IO,VM_PROT_DEFAULT,false)==clock+offset);
  ++cases;
 }
 assert(calls==1);
 for(unsigned offset=0;offset<=4092;offset+=4) {
  assert(io_map(0xb011000+offset,4,VM_WIMG_IO,VM_PROT_DEFAULT,false)==clock+offset);
  ++cases;
 }
 assert(calls==1);
 assert(io_map(0xb011050,8,VM_WIMG_IO,VM_PROT_DEFAULT,false)==clock+0x50);
 assert(!pbam_apcs_shared_mapping(NULL,&saved_bytes)&&saved_bytes==0);
 assert(!pbam_apcs_shared_mapping(&saved_va,NULL)&&saved_va==0);
 assert(!pbam_apcs_shared_mapping(NULL,NULL));
 ++cases;
}
#if !defined(PBAM_APCS_BASELINE) && !defined(PBAM_APCS_NONBOARD)
static void reject_bad(unsigned phase) {
 const uintptr_t bad[][2]={{0xb010fff,2},{0xb010000,8192},{0xb011fff,2},
 {0xb011000,4097},{0xb011008,0},{0xb011008,UINTPTR_MAX},{UINTPTR_MAX,1}};
 for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);++i) {
  reset(phase,4096);
  assert(!io_map(bad[i][0],bad[i][1],VM_WIMG_IO,VM_PROT_DEFAULT,false));
  assert(!calls&&!allocs&&!pbam_apcs_mapping_state);++cases;
 }
 for(unsigned flags=0;flags<8;flags++)for(unsigned prot=0;prot<8;prot++)for(unsigned unmappable=0;unmappable<2;unmappable++) {
  reset(phase,4096);
  const bool valid=flags==VM_WIMG_IO&&prot==VM_PROT_DEFAULT&&!unmappable;
  uintptr_t v=io_map(0xb011008,4,flags,prot,unmappable);
  assert((v!=0)==valid);assert(calls==(unsigned)valid);++cases;
 }
 // An accepted mapping cannot be converted to WC/RO/unmappable via reuse.
 reset(phase,4096);assert(io_map(0xb011050,8,VM_WIMG_IO,VM_PROT_DEFAULT,false));
 assert(!io_map(0xb011008,4,VM_WIMG_WCOMB,VM_PROT_DEFAULT,false));
 assert(!io_map(0xb011008,4,VM_WIMG_IO,VM_PROT_READ,false));
 assert(!io_map(0xb011008,4,VM_WIMG_IO,VM_PROT_DEFAULT,true));
 assert(calls==1);++cases;
}
static void page_and_other_devices(unsigned phase) {
 // Reject the entire overlapping 16 KiB footprint, including adjacent logical
 // ranges. This board has no proof for those extra physical pages.
 const uintptr_t overlaps[][2]={{0xb010000,1},{0xb010fff,1},{0xb011008,4},
 {0xb011050,8},{0xb012000,1},{0xb013fff,1}};
 for(unsigned i=0;i<sizeof(overlaps)/sizeof(overlaps[0]);++i) {
  reset(phase,16384);
  assert(!io_map(overlaps[i][0],overlaps[i][1],VM_WIMG_IO,VM_PROT_DEFAULT,false));
  assert(!calls&&!allocs);++cases;
 }
 for(unsigned page=4096;page<=16384;page*=4) {
  reset(phase,page);
  // Other devices retain original behavior, even non-default flags/protection.
  assert(io_map(0xb000000,4096,VM_WIMG_IO,VM_PROT_DEFAULT,false));
  assert(io_map(0xb002000,4096,VM_WIMG_IO,VM_PROT_DEFAULT,false));
  assert(calls==2&&!pbam_apcs_mapping_state);++cases;
  reset(phase,page);
  assert(io_map(0x01800000,16,VM_WIMG_WCOMB,VM_PROT_READ,true));
  assert(wcomb_calls==(phase<STARTUP_SUB_KMEM?1u:0u));
  assert(last_flags==VM_WIMG_WCOMB&&last_prot==VM_PROT_READ);
  assert(!pbam_apcs_mapping_state);++cases;
 }
}
static void failure_and_reentrancy(void) {
 reset(0,4096);
 uintptr_t early=io_map(0xb011008,4,VM_WIMG_IO,VM_PROT_DEFAULT,false);
 assert(early);
 startup_phase=STARTUP_SUB_KMEM;
 assert(io_map(0xb011000,4096,VM_WIMG_IO,VM_PROT_DEFAULT,false)==early-8);
 assert(calls==1&&!allocs);++cases;
 reset(STARTUP_SUB_KMEM,4096);reenter=true;
 assert(io_map(0xb011008,4,VM_WIMG_IO,VM_PROT_DEFAULT,false));
 assert(calls==1&&allocs==1&&pbam_apcs_mapping_state==2);++cases;
 for(unsigned state=1;state<=3;state+=2) {
  reset(STARTUP_SUB_KMEM,4096);pbam_apcs_mapping_state=state;
  for(unsigned cpu=0;cpu<8;cpu++) {
   vm_offset_t va=9;vm_size_t n=9;
   assert(!io_map(0xb011008,4,VM_WIMG_IO,VM_PROT_DEFAULT,false));
   assert(!pbam_apcs_shared_mapping(&va,&n)&&!va&&!n);++cases;
  }
  assert(!calls&&!allocs&&pbam_apcs_mapping_state==state);
 }
 for(unsigned bad=0;bad<3;bad++) {
  reset(STARTUP_SUB_KMEM,4096);
  zero_va=bad==0;misaligned_va=bad==1;
  if(bad==2)virtual_space_start=UINTPTR_MAX&~PAGE_MASK;
  assert(!io_map(0xb011008,4,VM_WIMG_IO,VM_PROT_DEFAULT,false));
  assert(pbam_apcs_mapping_state==3);
  const unsigned n=allocs;
  assert(!io_map(0xb011008,4,VM_WIMG_IO,VM_PROT_DEFAULT,false));
  assert(allocs==n);++cases;
 }
}
static void *mapper(void *arg) {
 uintptr_t v=io_map((uintptr_t)arg,4,VM_WIMG_IO,VM_PROT_DEFAULT,false);
 return (void *)v;
}
static void threaded_mapping(void) {
 reset(STARTUP_SUB_KMEM,4096);block_mapper=1;
 pthread_t first,others[8];
 assert(!pthread_create(&first,NULL,mapper,(void *)0xb011008));
 while(!__atomic_load_n(&entered_mapper,__ATOMIC_ACQUIRE))sched_yield();
 for(unsigned i=0;i<8;i++)assert(!pthread_create(&others[i],NULL,mapper,(void *)0xb011050));
 for(unsigned i=0;i<8;i++) {
  void *v=(void *)99;assert(!pthread_join(others[i],&v)&&!v);++cases;
 }
 __atomic_store_n(&release_mapper,1u,__ATOMIC_RELEASE);
 void *value=NULL;assert(!pthread_join(first,&value)&&value);
 assert(calls==1&&allocs==1);
 for(unsigned i=0;i<8;i++) {
  void *v=NULL;assert(!pthread_create(&others[i],NULL,mapper,(void *)0xb011050));
  assert(!pthread_join(others[i],&v));
  assert((uintptr_t)v==(uintptr_t)value+0x48);++cases;
 }
 assert(calls==1&&allocs==1);
}
#endif
int main(void) {
#ifdef PBAM_APCS_NONBOARD
 for(unsigned phase=0;phase<=STARTUP_SUB_KMEM;phase+=STARTUP_SUB_KMEM) {
  reset(phase,4096);
  uintptr_t a=io_map(0xb011000,4096,VM_WIMG_IO,VM_PROT_DEFAULT,false);
  uintptr_t b=io_map(0xb011008,4,VM_WIMG_IO,VM_PROT_DEFAULT,false);
  assert(a&&b==a+4096+8&&calls==2);
  assert(io_map(0xb011008,4,VM_WIMG_WCOMB,VM_PROT_READ,true));
  assert(calls==3&&last_flags==VM_WIMG_WCOMB&&last_prot==VM_PROT_READ);
 }
 puts("PASS non-PBAM original io_map behavior, including independent aliases");
 return 0;
#endif
 serial_mapping(0);
#if !defined(PBAM_APCS_BASELINE) && !defined(PBAM_APCS_NONBOARD)
 serial_mapping(STARTUP_SUB_KMEM);
 reject_bad(0);reject_bad(STARTUP_SUB_KMEM);
 page_and_other_devices(0);page_and_other_devices(STARTUP_SUB_KMEM);
 failure_and_reentrancy();threaded_mapping();
 printf("PASS %u shared APCC io_map host cases; no physical mappings/edge lease/GPU execution\n",cases);
#endif
 return 0;
}
