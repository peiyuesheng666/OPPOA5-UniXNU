#pragma once
/* PBAM00 diagnostic selector only. This header contains NO physical reader,
 * framebuffer writer or mapping authorization. A future hardware caller must
 * establish guarded, clock-accessible MDSS first. SSPP addresses may be IOVAs.
 * A callback fault/stall is not recoverable by this function. */
#include <libfdt.h>
typedef int (*PbamDisplayRead32)(void *,unsigned long long,unsigned *);
static int PbamDisplayReadAddress(unsigned long long address) {
 if (address==0x1a01004ULL || address==0x1a6b800ULL) return 1;
 static const unsigned ctl[]={0x2000,0x2200,0x2400},co[]={0x14,0,4};
 static const unsigned pipe[]={0x5000,0x15000,0x17000,0x25000};
 static const unsigned off[]={0,8,0xc,0x10,0x14,0x24,0x30,0x38,0x70};
 for (unsigned c=0;c<3;c++) for (unsigned j=0;j<3;j++)
  if (address==0x1a00000ULL+ctl[c]+co[j]) return 1;
 for (unsigned p=0;p<4;p++) for (unsigned j=0;j<9;j++)
  if (address==0x1a00000ULL+pipe[p]+off[j]) return 1;
 return 0;
}
typedef struct {
 unsigned intf_select,timing_enable,control[3][3],pipe[4][9];
 unsigned global_valid,control_valid,pipe_valid;
} PbamDisplaySample;
static int PbamDisplayCells(const void *dt,int n,const char *name,
                            const unsigned *wanted,unsigned count) {
 int len;const fdt32_t *p=fdt_getprop(dt,n,name,&len);
 if (!p || len!=(int)(count*4)) return 0;
 for (unsigned i=0;i<count;i++) if (fdt32_ld(p+i)!=wanted[i]) return 0;
 return 1;
}
static int PbamDisplayEnabled(const void *dt,int n) {
 int len;const char *s=fdt_getprop(dt,n,"status",&len);
 return s ? ((len==3 && !memcmp(s,"ok",3)) || (len==5 && !memcmp(s,"okay",5))) : len==-FDT_ERR_NOTFOUND;
}
static int PbamDisplaySnapshot(const void *dt,unsigned length,PbamDisplayRead32 rd,
                               void *context,PbamDisplaySample *out) {
 if (!out) return 0;
 *out=(PbamDisplaySample){0};
 static const unsigned board[]={11,1,18031},msm[]={338,0};
 static const unsigned ranges[]={0,0,0,0xffffffffu};
 static const unsigned reg[]={0x1a00000,0x90000,0x1ab0000,0x1040};
 static const unsigned mdp[]={0x1000},vig[]={0x5000},rgb[]={0x15000,0x17000};
 static const unsigned dma[]={0x25000},ctl[]={0x2000,0x2200,0x2400};
 static const unsigned intf[]={0x6b000,0x6b800,0x6c000};
 if (!dt || !rd || fdt_check_full(dt,length) || fdt_address_cells(dt,0)!=2 ||
     fdt_size_cells(dt,0)!=2 || !PbamDisplayCells(dt,0,"qcom,board-id",board,3) ||
     !PbamDisplayCells(dt,0,"qcom,msm-id",msm,2)) return 0;
 int soc=fdt_path_offset(dt,"/soc");
 if (soc<0 || fdt_address_cells(dt,soc)!=1 || fdt_size_cells(dt,soc)!=1 ||
     !PbamDisplayEnabled(dt,soc) || !PbamDisplayCells(dt,soc,"ranges",ranges,4)) return 0;
 int n=fdt_path_offset(dt,"/soc/qcom,mdss_mdp@1a00000"),len;
 if (n<0 || fdt_parent_offset(dt,n)!=soc || !PbamDisplayEnabled(dt,n) ||
     fdt_node_check_compatible(dt,n,"qcom,mdss_mdp")) return 0;
 static const char names[]="mdp_phys\0vbif_phys";
 const char *actual=fdt_getprop(dt,n,"reg-names",&len);
 if (!actual || len!=(int)sizeof(names) || memcmp(actual,names,sizeof(names))) return 0;
 if (!PbamDisplayCells(dt,n,"reg",reg,4) ||
     !PbamDisplayCells(dt,n,"qcom,mdss-mdp-reg-offset",mdp,1) ||
     !PbamDisplayCells(dt,n,"qcom,mdss-pipe-vig-off",vig,1) ||
     !PbamDisplayCells(dt,n,"qcom,mdss-pipe-rgb-off",rgb,2) ||
     !PbamDisplayCells(dt,n,"qcom,mdss-pipe-dma-off",dma,1) ||
     !PbamDisplayCells(dt,n,"qcom,mdss-ctl-off",ctl,3) ||
     !PbamDisplayCells(dt,n,"qcom,mdss-intf-off",intf,3)) return 0;
 // Global interface select is MDP-relative. Pipe/CTL/INTF bases are
 // MDSS-relative: do not add mdp-reg-offset to those a second time.
 if (!rd(context,0x1a01004ULL,&out->intf_select)) return 0;
 out->global_valid=1;
 // Record raw unsupported/off/all-ones states, but perform no follow-up reads.
 if (out->intf_select!=0x100) return 1;
 if (!rd(context,0x1a6b800ULL,&out->timing_enable)) return 0;
 out->global_valid|=2;
 if (out->timing_enable!=1) return 1;
 static const unsigned control_offsets[]={0x14,0,4};
 for (unsigned c=0;c<3;c++) {
  for (unsigned j=0;j<3;j++)
   if (!rd(context,0x1a00000ULL+ctl[c]+control_offsets[j],&out->control[c][j])) return 0;
  out->control_valid|=1u<<c;
 }
 static const unsigned pipes[]={0x5000,0x15000,0x17000,0x25000};
 static const unsigned offsets[]={0,8,0xc,0x10,0x14,0x24,0x30,0x38,0x70};
 for (unsigned p=0;p<4;p++) {
  for (unsigned j=0;j<9;j++)
   if (!rd(context,0x1a00000ULL+pipes[p]+offsets[j],&out->pipe[p][j])) return 0;
  out->pipe_valid|=1u<<p;
 }
 return 1;
}
