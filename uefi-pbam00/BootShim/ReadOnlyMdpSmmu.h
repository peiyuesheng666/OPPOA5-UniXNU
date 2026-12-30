#pragma once
/* Diagnostic only. No physical reader, writes, translation walker or pixel
 * permission. Caller must independently establish guarded MMIO accessibility.
 * All MMIO must pass this module's separate aligned-address allowlist.
 */
#include <libfdt.h>
typedef int (*PbamSmmuRead32)(void *,unsigned long long,unsigned *);
static int PbamSmmuCells(const void *dt,int n,const char *name,
                            const unsigned *wanted,unsigned count) {
 int len;const fdt32_t *p=fdt_getprop(dt,n,name,&len);
 if (!p || len!=(int)(count*4)) return 0;
 for (unsigned i=0;i<count;i++) if (fdt32_ld(p+i)!=wanted[i]) return 0;
 return 1;
}
static int PbamSmmuEnabled(const void *dt,int n) {
 int len;const char *s=fdt_getprop(dt,n,"status",&len);
 return s ? ((len==3 && !memcmp(s,"ok",3)) || (len==5 && !memcmp(s,"okay",5))) : len==-FDT_ERR_NOTFOUND;
}

typedef struct { unsigned index,smr,s2cr; } PbamMdpSmmuMatch;
typedef struct {
 unsigned id0,id1,cr0,global_valid,groups,scanned,matches,stored;
 unsigned layout_supported,scan_complete;
 PbamMdpSmmuMatch match[4];
} PbamMdpSmmuSample;
static int PbamMdpSmmuReadAddress(unsigned long long address) {
 if (address==0x1e00000ULL || address==0x1e00020ULL || address==0x1e00024ULL) return 1;
 return !(address&3) &&
    ((address>=0x1e00800ULL && address<0x1e00a00ULL) ||
     (address>=0x1e00c00ULL && address<0x1e00e00ULL));
}
static int PbamMdpSmmuDescriptor(const void *dt,unsigned length) {
 static const unsigned board[]={11,1,18031},msm[]={338,0},ranges[]={0,0,0,0xffffffffu};
 static const unsigned regs[]={0x1e00000,0x40000,0x1ee2000,0x20};
 if (!dt || fdt_check_full(dt,length) || fdt_address_cells(dt,0)!=2 ||
     fdt_size_cells(dt,0)!=2 || !PbamSmmuCells(dt,0,"qcom,board-id",board,3) ||
     !PbamSmmuCells(dt,0,"qcom,msm-id",msm,2)) return 0;
 int soc=fdt_path_offset(dt,"/soc");
 if (soc<0 || !PbamSmmuEnabled(dt,soc) || fdt_address_cells(dt,soc)!=1 ||
     fdt_size_cells(dt,soc)!=1 || !PbamSmmuCells(dt,soc,"ranges",ranges,4)) return 0;
 int iommu=fdt_path_offset(dt,"/soc/qcom,iommu@1e00000");
 if (iommu<0 || fdt_parent_offset(dt,iommu)!=soc || !PbamSmmuEnabled(dt,iommu) ||
     fdt_node_check_compatible(dt,iommu,"qcom,qsmmu-v500") ||
     !PbamSmmuCells(dt,iommu,"reg",regs,4)) return 0;
 unsigned two[]={2};
 if (!PbamSmmuCells(dt,iommu,"#iommu-cells",two,1)) return 0;
 int len;const char *names=fdt_getprop(dt,iommu,"reg-names",&len);
 static const char wanted[]="base\0tcu-base";
 if (!names || len!=(int)sizeof(wanted) || memcmp(names,wanted,sizeof(wanted))) return 0;
 // This plan does not use any secure-config alias or firmware service.
 if (fdt_getprop(dt,iommu,"calxeda,smmu-secure-config-access",&len) ||
     len!=-FDT_ERR_NOTFOUND) return 0;
 int cb=fdt_path_offset(dt,"/soc/qcom,mdss_mdp@1a00000/qcom,smmu_mdp_unsec_cb");
 int mdp=fdt_path_offset(dt,"/soc/qcom,mdss_mdp@1a00000");
 if (mdp<0 || !PbamSmmuEnabled(dt,mdp) ||
     fdt_node_check_compatible(dt,mdp,"qcom,mdss_mdp") ||
     cb<0 || fdt_parent_offset(dt,cb)!=mdp || !PbamSmmuEnabled(dt,cb) ||
     fdt_node_check_compatible(dt,cb,"qcom,smmu_mdp_unsec")) return 0;
 const fdt32_t *ids=fdt_getprop(dt,cb,"iommus",&len);
 return ids && len==12 && fdt32_ld(ids)==fdt_get_phandle(dt,iommu) &&
        fdt32_ld(ids)!=0 && fdt32_ld(ids+1)==0xc00 && fdt32_ld(ids+2)==0;
}
__attribute__((noinline)) static int PbamMdpSmmuSnapshot(const void *dt,unsigned length,PbamSmmuRead32 rd,
                              void *context,PbamMdpSmmuSample *out) {
 if (!out) return 0;
 *out=(PbamMdpSmmuSample){0};
 if (!rd || !PbamMdpSmmuDescriptor(dt,length)) return 0;
 if (!rd(context,0x1e00020ULL,&out->id0)) return 0;
 out->global_valid=1;
 if (!rd(context,0x1e00024ULL,&out->id1)) return 0;
 out->global_valid=3;
 if (!rd(context,0x1e00000ULL,&out->cr0)) return 0;
 out->global_valid=7;
 // Intentionally support only non-extended stream matching, <=128 entries,
 // the exact 256KiB FDT window, and a SID field wide enough for MDP0xc00.
 // Unsupported ID/CR values remain raw diagnostic evidence, never bypass proof.
 unsigned sidbits=(out->id0>>9)&15,groups=out->id0&255;
 unsigned shift=(out->id1>>31)?16:12;
 unsigned half_shift=shift+((out->id1>>28)&7)+1;
 if (out->id0==0xffffffffu || out->id1==0xffffffffu || out->cr0==0xffffffffu ||
     !(out->id0&(1u<<27)) || (out->id0&(1u<<8)) || (out->cr0&(1u<<3)) ||
     sidbits<12 || !groups || groups>128 || half_shift!=17 ||
     !(out->id1&255) || ((out->id1>>16)&255)>(out->id1&255)) return 1;
 out->layout_supported=1;out->groups=groups;
 for (unsigned i=0;i<groups;i++) {
  unsigned smr;
  if (!rd(context,0x1e00800ULL+4*i,&smr)) return 0;
  out->scanned=i+1;
  unsigned mask=(smr>>16)&0x7fff,id=smr&0x7fff;
  if (!(smr&(1u<<31)) || ((0xc00u^id)&~mask&0x7fff)) continue;
  out->matches++;
  if (out->stored<4) {
   unsigned s2cr;
   if (!rd(context,0x1e00c00ULL+4*i,&s2cr)) return 0;
   out->match[out->stored++]=(PbamMdpSmmuMatch){i,smr,s2cr};
  }
 }
 out->scan_complete=1;
 return 1;
}
