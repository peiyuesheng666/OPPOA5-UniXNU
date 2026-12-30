/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "GicRuntimeBinding.h"
#include "GicStateSnapshot.h"
#include <libfdt.h>
/* Mu libfdt environment intentionally provides no libc strcmp. */
static int same(const char *a,const char *b) {
 while(*a && *a==*b){a++;b++;}
 return *a==*b;
}
/* fdt_check_full checks byte layout. Also reject duplicate relevant properties:
 * first-match lookups must not silently choose conflicting topology metadata. */
static const void *property(const void *dt,int node,const char *name,int *length) {
 int off,hits=0;const void *found=0;*length=-FDT_ERR_NOTFOUND;
 fdt_for_each_property_offset(off,dt,node){
  int n;const char *key;const void *v=fdt_getprop_by_offset(dt,off,&key,&n);
  if(!v || n<0){*length=-FDT_ERR_BADSTRUCTURE;return 0;}
  if(same(key,name)){found=v;*length=n;if(++hits!=1){*length=-FDT_ERR_BADVALUE;return 0;}}
 }
 if(off!=-FDT_ERR_NOTFOUND){*length=-FDT_ERR_BADSTRUCTURE;return 0;}
 return found;
}
static int absent(const void *dt,int n,const char *key) {
 int len;return !property(dt,n,key,&len) && len==-FDT_ERR_NOTFOUND;
}
static int words(const void *dt,int n,const char *key,const uint32_t *v,unsigned count) {
 int len;const fdt32_t *p=property(dt,n,key,&len);
 if(!p || len!=(int)(4*count))return 0;
 for(unsigned i=0;i<count;i++)if(fdt32_ld(p+i)!=v[i])return 0;
 return 1;
}
static int word(const void *dt,int n,const char *key,uint32_t value) {
 return words(dt,n,key,&value,1);
}
static int literal(const void *dt,int n,const char *key,const char *v,unsigned bytes) {
 int len;const void *p=property(dt,n,key,&len);
 return p && len==(int)bytes && !memcmp(p,v,bytes);
}
static int enabled(const void *dt,int n) {
 return absent(dt,n,"status") || literal(dt,n,"status","okay",5) || literal(dt,n,"status","ok",3);
}
static int no_irq_remap(const void *dt,int n) {
 return absent(dt,n,"interrupt-map") && absent(dt,n,"interrupt-map-mask") &&
  absent(dt,n,"interrupts-extended");
}
static int empty(const void *dt,int n,const char *key) {
 int len;return property(dt,n,key,&len) && len==0;
}
static int handle(const void *dt,int n,uint32_t *out) {
 int a,b;const fdt32_t *x=property(dt,n,"phandle",&a),*y=property(dt,n,"linux,phandle",&b);
 if(!x || a!=4 || (y?(b!=4 || fdt32_ld(y)!=fdt32_ld(x)):b!=-FDT_ERR_NOTFOUND))return 0;
 *out=fdt32_ld(x);return *out && *out!=UINT32_MAX;
}
/* Parse each node's compatible only once. This full-tree pass is bounded by
 * the one-MiB input and node cap; no allocation or recursive traversal. */
static int topology_kinds(const void *dt,int n) {
 static const char *gics[]={"qcom,msm-qgic2","arm,gic-400","arm,cortex-a15-gic",
  "arm,cortex-a7-gic","arm,cortex-a9-gic","arm,pl390","arm,arm11mp-gic","arm,gic-v2","arm,gic-v3"};
 int len;const char *p=property(dt,n,"compatible",&len);int flags=0;
 if(!p)return len==-FDT_ERR_NOTFOUND?0:-1;
 if(len<=0)return -1;
 while(len){
  const char *end=memchr(p,0,(unsigned)len);
  if(!end || end==p)return -1;
  unsigned used=(unsigned)(end-p)+1;
  for(unsigned i=0;i<sizeof(gics)/sizeof(gics[0]);i++)if(same(p,gics[i]))flags|=1;
  if(same(p,"qcom,mpm-gic"))flags|=2;
  if(same(p,"arm,armv8-timer"))flags|=4;
  p+=used;len-=(int)used;
 }
 return flags;
}
static int unique_named_child(const void *dt,int parent,const char *wanted) {
 int node,found=-1;
 fdt_for_each_subnode(node,dt,parent){
  int len;const char *name=fdt_get_name(dt,node,&len);
  if(!name || len<0)return -1;
  if(same(name,wanted)){
   if(found>=0)return -1;
   found=node;
  }
 }
 return node==-FDT_ERR_NOTFOUND?found:-1;
}
int PbamValidateGicRuntimeBinding(const void *dt,unsigned available,PbamGicRuntimeBinding *out) {
 if(!out)return PBAM_GIC_BIND_INVALID;
 memset(out,0,sizeof(*out));
 if(!dt || ((uintptr_t)dt&7))return PBAM_GIC_BIND_INVALID;
 if(available<sizeof(struct fdt_header) || available>PBAM_GIC_FDT_MAX_BYTES)return PBAM_GIC_BIND_BOUNDS;
 if(fdt_check_full(dt,available))return PBAM_GIC_BIND_FDT;
 unsigned total=fdt_totalsize(dt);
 if(total>available || total>PBAM_GIC_FDT_MAX_BYTES)return PBAM_GIC_BIND_BOUNDS;
 const uint32_t board[]={11,1,18031},msm[]={0x152,0},pmic[]={0x10016,0x25,0,0};
 if(!words(dt,0,"qcom,board-id",board,3) || !words(dt,0,"qcom,msm-id",msm,2) ||
    !words(dt,0,"qcom,pmic-id",pmic,4) || !literal(dt,0,"compatible","qcom,qrd",9) ||
    !word(dt,0,"#address-cells",2) || !word(dt,0,"#size-cells",2) || !enabled(dt,0))return PBAM_GIC_BIND_BOARD;
 if(!((literal(dt,0,"qcom,msm-name","SDM450",7) && literal(dt,0,"qcom,pmic-name","PMI632",7)) ||
      (absent(dt,0,"qcom,msm-name") && absent(dt,0,"qcom,pmic-name"))))return PBAM_GIC_BIND_BOARD;
 int soc=unique_named_child(dt,0,"soc");
 /* Child32 -> parent64 -> size32, exact identity range covering these pages.
  * Do not confuse this four-cell ranges with the four-cell GIC reg tuple. */
 const uint32_t ranges[]={0,0,0,UINT32_MAX};
 if(soc<0 || !word(dt,soc,"#address-cells",1) || !word(dt,soc,"#size-cells",1) ||
    !words(dt,soc,"ranges",ranges,4) || !literal(dt,soc,"compatible","simple-bus",11) ||
    !enabled(dt,soc) || !no_irq_remap(dt,soc) || !no_irq_remap(dt,0))return PBAM_GIC_BIND_BUS;
 int gic=-1,mpm=-1,timer=-1,node=-1;unsigned nodes=0,gics=0,mpms=0,timers=0;
 while((node=fdt_next_node(dt,node,0))>=0){
  if(++nodes>PBAM_GIC_FDT_MAX_NODES)return PBAM_GIC_BIND_BOUNDS;
  int kinds=topology_kinds(dt,node);
  if(kinds<0)return PBAM_GIC_BIND_FDT;
  if(kinds&1){gic=node;gics++;}if(kinds&2){mpm=node;mpms++;}if(kinds&4){timer=node;timers++;}
 }
 if(node!=-FDT_ERR_NOTFOUND)return PBAM_GIC_BIND_FDT;
 if(gics!=1 || mpms!=1 || timers!=1 || gic!=unique_named_child(dt,soc,"interrupt-controller@b000000") ||
    mpm!=unique_named_child(dt,soc,"wake-gic@601d4") || timer!=unique_named_child(dt,soc,"timer"))return PBAM_GIC_BIND_TOPOLOGY;
 const uint32_t reg[]={PBAM_GICD_BASE,PBAM_GIC_PAGE_BYTES,PBAM_GICC_BASE,PBAM_GIC_PAGE_BYTES};
 const char mpm_compat[]="qcom,mpm-gic-msm8953\0qcom,mpm-gic";
 const uint32_t mpmreg[]={0x601d4,0x1000,0xb011008,4},mpmirq[]={0,171,1};
 uint32_t gh=0,mh=0;
 if(!literal(dt,gic,"compatible","qcom,msm-qgic2",15) || !words(dt,gic,"reg",reg,4) ||
    !handle(dt,gic,&gh) || !handle(dt,mpm,&mh) || gh==mh ||
    !literal(dt,mpm,"compatible",mpm_compat,sizeof(mpm_compat)) ||
    !words(dt,mpm,"reg",mpmreg,4) || !words(dt,mpm,"interrupts",mpmirq,3) ||
    !word(dt,mpm,"qcom,num-mpm-irqs",96))return PBAM_GIC_BIND_TOPOLOGY;
 int critical[]={gic,mpm};
 for(unsigned i=0;i<2;i++){
  int n=critical[i];
  if(!enabled(dt,n) || !empty(dt,n,"interrupt-controller") || !word(dt,n,"#interrupt-cells",3) ||
     !word(dt,n,"interrupt-parent",gh) || !no_irq_remap(dt,n))return PBAM_GIC_BIND_TOPOLOGY;
 }
 /* Both handle spellings are checked independently; a first-match resolver
  * must not hide a duplicate controller handle on a different node. */
 node=-1;
 while((node=fdt_next_node(dt,node,0))>=0){
  static const char *keys[]={"phandle","linux,phandle"};
  for(unsigned i=0;i<2;i++){
   int len;const fdt32_t *v=property(dt,node,keys[i],&len);
   if(!v){if(len!=-FDT_ERR_NOTFOUND)return PBAM_GIC_BIND_FDT;continue;}
   if(len!=4)return PBAM_GIC_BIND_FDT;
   uint32_t h=fdt32_ld(v);
   if((h==gh && node!=gic) || (h==mh && node!=mpm))return PBAM_GIC_BIND_TOPOLOGY;
  }
 }
 if(node!=-FDT_ERR_NOTFOUND)return PBAM_GIC_BIND_FDT;
 if(!word(dt,0,"interrupt-parent",mh) ||
    !(absent(dt,soc,"interrupt-parent") || word(dt,soc,"interrupt-parent",mh)))return PBAM_GIC_BIND_TOPOLOGY;
 const uint32_t irq[]={1,2,0xff08,1,3,0xff08,1,4,0xff08,1,1,0xff08};
 if(!enabled(dt,timer) || !literal(dt,timer,"compatible","arm,armv8-timer",16) ||
    !words(dt,timer,"interrupts",irq,12) || !word(dt,timer,"clock-frequency",19200000) ||
    !(absent(dt,timer,"interrupt-parent") || word(dt,timer,"interrupt-parent",mh)) ||
    !no_irq_remap(dt,timer))return PBAM_GIC_BIND_TIMER;
 /* Values derived only after exact validation. PPI20 follows the separately
  * archived Recovery translator/consumer evidence, not a QEMU default.
  * Still NOT proof of current enable/group/routing or IRQ delivery. */
 *out=(PbamGicRuntimeBinding){PBAM_GICD_BASE,PBAM_GICC_BASE,PBAM_GIC_PAGE_BYTES,
   18031,19200000,20,8,gh,mh,gic,mpm,timer};
 return PBAM_GIC_BIND_OK;
}
