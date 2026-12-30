/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
/* Standard PSCI queries only. OFF samples are not a park/lifetime/RAM grant.
 * Callback cannot contain firmware stalls; existing hardware guard is required. */
#include <libfdt.h>
#include <string.h>
#define PBAM_PSCI_VERSION 0x84000000u
#define PBAM_PSCI_FEATURES 0x8400000au
#define PBAM_PSCI_AFFINITY64 0xc4000004u
#define PBAM_PSCI_UNKNOWN 0x7fffffffu
static const unsigned PbamPsciMpidrs[8]={0,1,2,3,0x100,0x101,0x102,0x103};
typedef int (*PbamPsciQuery)(void *,unsigned,unsigned,unsigned,unsigned *);
typedef int (*PbamPsciContinue)(void *);
typedef struct {
 unsigned version,features,state[2][8],calls,mask,stopped;
} PbamPsciSample;
static int PbamPsciString(const void *dt,int node,const char *name,const char *value,unsigned bytes) {
 int n;const void *p=fdt_getprop(dt,node,name,&n);
 return p && n==(int)bytes && !memcmp(p,value,bytes);
}
static int PbamPsciWord(const void *dt,int node,const char *name,unsigned value) {
 int n;const fdt32_t *p=fdt_getprop(dt,node,name,&n);
 return p && n==4 && fdt32_ld(p)==value;
}
static int PbamPsciEnabled(const void *dt,int node) {
 int n;const char *p=fdt_getprop(dt,node,"status",&n);
 return p ? ((n==3 && !memcmp(p,"ok",3)) || (n==5 && !memcmp(p,"okay",5))) : n==-FDT_ERR_NOTFOUND;
}
static int PbamPsciSelect(const void *dt,unsigned bytes) {
 if(!dt || bytes<sizeof(struct fdt_header) || fdt_check_full(dt,bytes) || !PbamPsciEnabled(dt,0))return 0;
 int n;const fdt32_t *p=fdt_getprop(dt,0,"qcom,board-id",&n);
 if(!p || n!=12 || fdt32_ld(p)!=11 || fdt32_ld(p+1)!=1 || fdt32_ld(p+2)!=18031)return 0;
 p=fdt_getprop(dt,0,"qcom,msm-id",&n);
 if(!p || n!=8 || fdt32_ld(p)!=338 || fdt32_ld(p+1)!=0)return 0;
 int psci=fdt_path_offset(dt,"/psci"),cpus=fdt_path_offset(dt,"/cpus");
 if(psci<0 || cpus<0 || !PbamPsciEnabled(dt,psci) || !PbamPsciEnabled(dt,cpus) ||
  !PbamPsciString(dt,psci,"compatible","arm,psci-1.0",sizeof("arm,psci-1.0")) ||
  !PbamPsciString(dt,psci,"method","smc",sizeof("smc")) ||
  !PbamPsciWord(dt,cpus,"#address-cells",1) || !PbamPsciWord(dt,cpus,"#size-cells",0))return 0;
 unsigned seen=0;int cpu;
 fdt_for_each_subnode(cpu,dt,cpus) {
  int len;const char *name=fdt_get_name(dt,cpu,&len);
  if(name && len==7 && !memcmp(name,"cpu-map",7))continue;
  if(!name || len<5 || memcmp(name,"cpu@",4) || !PbamPsciEnabled(dt,cpu) ||
   !PbamPsciString(dt,cpu,"device_type","cpu",sizeof("cpu")) ||
   !PbamPsciString(dt,cpu,"enable-method","psci",sizeof("psci")))return 0;
  p=fdt_getprop(dt,cpu,"reg",&n);if(!p || n!=4)return 0;
  unsigned i;for(i=0;i<8;i++)if(fdt32_ld(p)==PbamPsciMpidrs[i])break;
  if(i==8 || (seen&(1u<<i)))return 0;
  seen|=1u<<i;
 }
 return cpu==-FDT_ERR_NOTFOUND && seen==255;
}
/* Fixed call schedule: no arbitrary function-ID dispatch, CPU_ON/OFF/SUSPEND,
 * reset, vendor SMC, peripheral access, allocations or writes. */
static int PbamPsciStep(PbamPsciQuery query,PbamPsciContinue next,void *ctx,PbamPsciSample *s,unsigned *out) {
 if(s->stopped || s->calls>=18 || next(ctx)!=1){s->stopped=1;return 0;}
 unsigned step=s->calls++,id=PBAM_PSCI_AFFINITY64,a=0;
 if(step==0)id=PBAM_PSCI_VERSION;
 else if(step==1){id=PBAM_PSCI_FEATURES;a=PBAM_PSCI_AFFINITY64;}
 else a=PbamPsciMpidrs[(step-2)%8];
 if(query(ctx,id,a,0,out)!=1){s->stopped=1;return 0;}
 s->mask|=1u<<step;
 if(next(ctx)!=1){s->stopped=1;return 0;}
 return 1;
}
static int PbamPsciObserve(const void *dt,unsigned bytes,unsigned long long mpidr,
 PbamPsciQuery query,PbamPsciContinue next,void *ctx,PbamPsciSample *s) {
 if(!s)return -1;
 memset(s,0,sizeof *s);s->version=s->features=PBAM_PSCI_UNKNOWN;
 for(unsigned f=0;f<2;f++)for(unsigned i=0;i<8;i++)s->state[f][i]=PBAM_PSCI_UNKNOWN;
 if(!query || !next)return -1;
 unsigned own;for(own=0;own<8;own++)if(mpidr==PbamPsciMpidrs[own])break;
 if(own==8 || !PbamPsciSelect(dt,bytes))return -2;
 if(!PbamPsciStep(query,next,ctx,s,&s->version))return -3;
 if((s->version>>16)!=1)return -4;
 if(!PbamPsciStep(query,next,ctx,s,&s->features))return -3;
 if(s->features!=0)return -5;
 for(unsigned f=0;f<2;f++)for(unsigned i=0;i<8;i++) {
  if(!PbamPsciStep(query,next,ctx,s,&s->state[f][i]))return -3;
  if(s->state[f][i]>2 || (i==own && s->state[f][i]!=0))return -6;
 }
 if(next(ctx)!=1){s->stopped=1;return -3;}
 return s->calls==18 && s->mask==0x3ffff ? 1 : -7;
}
