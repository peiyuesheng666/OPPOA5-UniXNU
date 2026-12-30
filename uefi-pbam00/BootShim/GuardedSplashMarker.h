#pragma once
/* Pure eligibility/bounded renderer. No MMIO implementation, direct physical
 * pointer or deployment permission. Hardware caller must acquire both samples
 * in this boot and independently enforce CPU access/state and debug guard.
 */
#include "ReadOnlyDisplay.h"
#include "ReadOnlyMdpContext.h"
typedef struct { unsigned long long base;unsigned stride,bytes; } PbamMarkerPlan;
static unsigned long long PbamMarkerU64(const fdt32_t *v) {
 return ((unsigned long long)fdt32_ld(v)<<32)|fdt32_ld(v+1);
}
/* Caller must first validate the full FDT and MDSS descriptor in this call.
 * Shared owner-range check for the existing RGB24 frame and native BGRX32
 * transition. bytes includes any mapping padding. No physical accesses. */
/* Keep an auditable single traversal boundary even when only range helper calls it. */
__attribute__((noinline)) static int PbamMarkerOwnerBytes(const void *dt,unsigned bytes) {
 int reserved=fdt_path_offset(dt,"/reserved-memory"),len;
 if (reserved<0 || fdt_address_cells(dt,reserved)!=2 || fdt_size_cells(dt,reserved)!=2) return 0;
 const void *ranges=fdt_getprop(dt,reserved,"ranges",&len);
 if (!ranges || len!=0) return 0;
 int splash=fdt_path_offset(dt,"/reserved-memory/splash_region@0x90001000");
 static const unsigned splash_reg[]={0,0x90001000,0,0x13ff000};
 if (splash<0 || fdt_parent_offset(dt,splash)!=reserved || !PbamDisplayEnabled(dt,splash) ||
     !PbamDisplayCells(dt,splash,"reg",splash_reg,4)) return 0;
 int ref=fdt_path_offset(dt,"/soc/qcom,mdss_mdp@1a00000/qcom,mdss_fb_primary/qcom,cont-splash-memory");
 if (ref<0) return 0;
 const fdt32_t *ph=fdt_getprop(dt,ref,"linux,contiguous-region",&len);
 if (!ph || len!=4 || !fdt32_ld(ph) || fdt_node_offset_by_phandle(dt,fdt32_ld(ph))!=splash) return 0;
 // The complete frame footprint must be inside actual DDR and the reservation.
 int mem=fdt_path_offset(dt,"/memory");const fdt32_t *reg=fdt_getprop(dt,mem,"reg",&len);
 if (!reg || len<=0 || len%16) return 0;
 unsigned long long start=0x90001000ULL,end=start+bytes;
 if(bytes<3283200 || bytes>0x13ff000 || end<=start)return 0;
 int contained=0;
 for (int i=0;i<len/4;i+=4) {
  unsigned long long b=PbamMarkerU64(reg+i),n=PbamMarkerU64(reg+i+2);
  if (n && b+n>b && start>=b && end<=b+n) contained=1;
 }
 if (!contained || end>0x91400000ULL) return 0;
 // The FDT header reservation map is independent of /reserved-memory.
 int reservations=fdt_num_mem_rsv(dt);
 if (reservations<0) return 0;
 for (int i=0;i<reservations;i++) {
  uint64_t b,n;
  if (fdt_get_mem_rsv(dt,i,&b,&n) || (n && (b+n<=b || (start<b+n && b<end)))) return 0;
 }
 // Refuse overlap with fixed owners. The seven exact size-only nodes below
 // are deferred Linux allocation requests, not fixed pre-kernel owners.
 int child;
 fdt_for_each_subnode(child,dt,reserved) {
  if (child==splash) continue;
  reg=fdt_getprop(dt,child,"reg",&len);
  if (!reg) {
   if (len!=-FDT_ERR_NOTFOUND) return 0;
   static const char names[][24]={"venus_region@0","secure_region@0","qseecom_region@0",
    "qseecom_ta_region","adsp_region@0","gpu_region@0","mem_dump_region"};
   static const unsigned sizes[]={0x800000,0x9800000,0x1000000,0x400000,0x400000,0x800000,0x2400000};
   const char *name=fdt_get_name(dt,child,&len);int known=0;
   for (unsigned i=0;i<7;i++) if (name && len==(int)strlen(names[i]) && !memcmp(name,names[i],(unsigned)len+1)) {
    unsigned size_cells[]={0,sizes[i]};
    if (!PbamDisplayCells(dt,child,"size",size_cells,2) ||
        fdt_node_check_compatible(dt,child,i==4?"removed-dma-pool":"shared-dma-pool")) return 0;
    known=1;
   }
   if (!known) return 0;
   continue;
  }
  if (len<=0 || len%16) return 0;
  for (int i=0;i<len/4;i+=4) {
   unsigned long long b=PbamMarkerU64(reg+i),n=PbamMarkerU64(reg+i+2);
   if (n && (b+n<=b || (start<b+n && b<end))) return 0;
  }
 }
 return 1;
}
__attribute__((noinline)) static int PbamMarkerEligibleRange(const void *dt,unsigned length,const PbamDisplaySample *display,
 const PbamMdpContextSample *context,unsigned current_el,unsigned long long sctlr,PbamMarkerPlan *out,
 unsigned owned_bytes,unsigned *owner_refused) {
 if(owner_refused)*owner_refused=0;
 if (!out) return 0;
 *out=(PbamMarkerPlan){0};
 /* Descriptor performs fdt_check_full(dt,length) before any tree lookup.
  * Do not scan the identical tree twice here. This is not a validation cache:
  * every eligibility call, including the final call, still validates afresh. */
 if (!dt || !display || !context || current_el!=4 || (sctlr&5) ||
     !PbamMdpSmmuDescriptor(dt,length)) return 0;
 if (display->global_valid!=3 || display->control_valid!=7 || display->pipe_valid!=15 ||
     display->intf_select!=0x100 || display->timing_enable!=1) return 0;
 static const unsigned controls[3][3]={{0x1f20,0x200,0},{0x1f00,0,0},{0x1f00,0,0}};
 if (memcmp(display->control,controls,sizeof controls)) return 0;
 static const unsigned rgb0[]={0x05f002d0,0,0x05f002d0,0,0x90001000,2160,0x2243f,0x80000000,0};
 if (memcmp(display->pipe[1],rgb0,sizeof rgb0)) return 0;
 for (unsigned p=0;p<4;p++) if (p!=1) {
  for (unsigned i=0;i<9;i++)
   if (display->pipe[p][i]!=(i==7?0x80000000u:0)) return 0;
 }
 const PbamMdpSmmuSample *s=&context->route;
 if (context->route_completed!=1 || context->selected!=1 || context->valid!=4095 ||
     context->stable!=4095 || context->recheck_complete!=1 ||
     s->global_valid!=7 || s->layout_supported!=1 || s->scan_complete!=1 ||
     s->id0!=0x7c017e7a || s->id1!=0x4000001e || s->cr0!=0x200406 ||
     s->groups!=122 || s->scanned!=122 || s->matches!=1 || s->stored!=1 ||
     s->match[0].index!=38 || s->match[0].smr!=0x80000c00 || s->match[0].s2cr!=0x30000015) return 0;
 // Existing S1 disabled + S2 bypass: read-only observation, never force bypass.
 // Pin current relevant fields rather than trust uninitialised disabled TTBRs.
 if (context->words[0]!=0x1b009 || context->words[1]!=0 || context->words[2]!=0x30000080) return 0;
 /* Fresh enlarged ownership implies the legacy contained RGB24 footprint.
  * Same DDR/reservation/fixed-node gates; no cached authorization. */
 if(!PbamMarkerOwnerBytes(dt,owned_bytes)) {
  if(owner_refused)*owner_refused=1;
  return 0;
 }
 unsigned long long start=0x90001000ULL;
 out->base=start;out->stride=2160;out->bytes=2160*1520;
 return 1;
}
/* Legacy callers retain their exact footprint and fresh validation semantics. */
__attribute__((noinline)) static int PbamMarkerEligible(const void *dt,unsigned length,
 const PbamDisplaySample *display,const PbamMdpContextSample *context,
 unsigned current_el,unsigned long long sctlr,PbamMarkerPlan *out) {
 unsigned bytes=2160u*1520;
#ifdef PBAM_SPLASH_HANDOFF
 bytes=(bytes+4095u)&~4095u;
#endif
 return PbamMarkerEligibleRange(dt,length,display,context,current_el,sctlr,out,bytes,0);
}
/* Optional observer must only publish diagnostics; failure stops acquisition.
 * No sample from an earlier boot can authorize writes. Steps record progress,
 * not elapsed time, register values, drawing or execution of SEC. */
typedef int (*PbamMarkerProgress)(void *,unsigned);
typedef int (*PbamMarkerCpuState)(void *,unsigned *,unsigned long long *);
typedef struct {
 PbamDisplaySample display;PbamMdpContextSample context;PbamMarkerPlan plan;
 unsigned cpu_valid,el_before,el_after;unsigned long long sctlr_before,sctlr_after;
} PbamMarkerCapture;
__attribute__((noinline)) static int PbamMarkerAcquire(const void *dt,unsigned length,PbamDisplayRead32 display_read,
 PbamSmmuRead32 smmu_read,PbamMarkerCpuState cpu,void *ctx,PbamMarkerCapture *out,
 PbamMarkerProgress progress,void *progress_ctx) {
 if (!out) return 0;
 *out=(PbamMarkerCapture){0};
 if (!cpu || !display_read || !smmu_read) return 0;
#define MARKER_PROGRESS(step) do { if(progress && !progress(progress_ctx,step)) return 0; } while(0)
 MARKER_PROGRESS(1); /* zeroed, before CPU/FDT/MMIO acquisition */
 unsigned el;unsigned long long sctlr;
 if (!cpu(ctx,&el,&sctlr)) return 0;
 out->cpu_valid=1;out->el_before=el;out->sctlr_before=sctlr;
 if (el!=4 || (sctlr&5)) return 0;
 MARKER_PROGRESS(2);
 if (!PbamDisplaySnapshot(dt,length,display_read,ctx,&out->display)) return 0;
 MARKER_PROGRESS(3);
 if (!PbamMdpContextSnapshot(dt,length,smmu_read,ctx,&out->context)) return 0;
 MARKER_PROGRESS(4);
 PbamMarkerPlan first;
 if (!PbamMarkerEligible(dt,length,&out->display,&out->context,el,sctlr,&first)) return 0;
 MARKER_PROGRESS(5);
 PbamDisplaySample display_again;PbamMdpContextSample context_again;
 if (!PbamDisplaySnapshot(dt,length,display_read,ctx,&display_again)) return 0;
 MARKER_PROGRESS(6);
 if (!PbamMdpContextSnapshot(dt,length,smmu_read,ctx,&context_again)) return 0;
 MARKER_PROGRESS(7);
 if (memcmp(&display_again,&out->display,sizeof(display_again)) ||
     memcmp(&context_again,&out->context,sizeof(context_again))) return 0;
 MARKER_PROGRESS(8);
 if (!cpu(ctx,&el,&sctlr)) return 0;
 out->cpu_valid=3;out->el_after=el;out->sctlr_after=sctlr;
 MARKER_PROGRESS(9);
 int eligible=PbamMarkerEligible(dt,length,&display_again,&context_again,el,sctlr,&out->plan);
 MARKER_PROGRESS(10); /* publishes whether final eligibility RETURNED, even rejection */
#undef MARKER_PROGRESS
 return eligible;
}

static int PbamMarkerByteAddress(unsigned long long address) {
 if (address<0x90001000ULL) return 0;
 unsigned long long offset=address-0x90001000ULL;
 unsigned long long y=offset/2160,x=offset%2160;
 return y>=16 && y<48 && x>=16*3 && x<48*3;
}
typedef int (*PbamMarkerByteWrite)(void *,unsigned long long,unsigned char);
static int PbamMarkerDraw(const PbamMarkerPlan *plan,PbamMarkerByteWrite write,void *ctx,
                           unsigned *bytes_written) {
 if (!bytes_written) return 0;
 *bytes_written=0;
 if (!plan || !write || plan->base!=0x90001000ULL || plan->stride!=2160 || plan->bytes!=3283200) return 0;
 for (unsigned y=16;y<48;y++) for (unsigned x=16;x<48;x++) {
  // White border and black/white 4x4-cell checker, independent of RGB/BGR order.
  unsigned char value=(x==16 || x==47 || y==16 || y==47 || (((x-16)/8)^((y-16)/8))&1)?255:0;
  for (unsigned c=0;c<3;c++) {
   unsigned long long address=plan->base+(unsigned long long)y*2160+x*3+c;
   if (!PbamMarkerByteAddress(address) || !write(ctx,address,value)) return 0;
   (*bytes_written)++;
  }
 }
 return 1;
}

/* Write-only result: callback success plus ordering barrier, NOT verified RAM
 * contents, visible scanout, or proof of panel output. No pixel reader exists. */
typedef int (*PbamMarkerBarrier)(void *);
__attribute__((noinline)) static int PbamMarkerDrawOrdered(const PbamMarkerPlan *plan,PbamMarkerByteWrite write,
 PbamMarkerBarrier barrier,void *ctx,unsigned *written) {
 if (!written) return 0;
 *written=0;
 if (!barrier || !PbamMarkerDraw(plan,write,ctx,written)) return 0;
 return barrier(ctx);
}

/* Additional runtime exclusion: DTB, executing shim/stack, FV arena and journal
 * must not be mistaken for reusable splash RAM even if the FDT is inconsistent. */
static int PbamMarkerDisjoint(const PbamMarkerPlan *plan,unsigned long long address,
                             unsigned long long size) {
 if (!plan || plan->base!=0x90001000ULL || plan->stride!=2160 || plan->bytes!=3283200 ||
     !size || address+size<=address) return 0;
#ifdef PBAM_SPLASH_HANDOFF
 return address+size<=plan->base || address>=plan->base+0x322000ULL;
#else
 return address+size<=plan->base || address>=plan->base+plan->bytes;
#endif
}
