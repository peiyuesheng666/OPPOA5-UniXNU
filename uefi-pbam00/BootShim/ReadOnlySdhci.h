#pragma once
/* PBAM00 debug evidence only. Never declares DMA stopped or RAM owned.
 * Caller must arm recovery guard before supplying a hardware read callback.
 * A bus fault/stall cannot be recovered by the callback contract itself. */
#include <libfdt.h>
typedef int (*PbamSdhciRead32)(void *,unsigned long long,unsigned *);
typedef struct { unsigned core_mode,present_state,flags; } PbamSdhciSample;
#define PBAM_SD_CORE_VALID 1u
#define PBAM_SD_HC_ENABLED 2u
#define PBAM_SD_PRESENT_VALID 4u
static int PbamSdhciSnapshot(const void *dt,unsigned length,PbamSdhciRead32 read32,
                            void *context,PbamSdhciSample *out) {
    if (!out) return 0;
    out->core_mode=out->present_state=out->flags=0;
    if (!dt || !read32 || fdt_check_full(dt,length) ||
        fdt_address_cells(dt,0)!=2 || fdt_size_cells(dt,0)!=2) return 0;
    int n,len;
    const fdt32_t *p=fdt_getprop(dt,0,"qcom,board-id",&len);
    if (!p || len!=12 || fdt32_ld(p)!=11 || fdt32_ld(p+1)!=1 || fdt32_ld(p+2)!=18031) return 0;
    p=fdt_getprop(dt,0,"qcom,msm-id",&len);
    if (!p || len!=8 || fdt32_ld(p)!=338 || fdt32_ld(p+1)) return 0;
    int soc=fdt_path_offset(dt,"/soc");
    if (soc<0 || fdt_address_cells(dt,soc)!=1 || fdt_size_cells(dt,soc)!=1) return 0;
    p=fdt_getprop(dt,soc,"ranges",&len);
    if (!p || len!=16 || fdt32_ld(p) || fdt32_ld(p+1) || fdt32_ld(p+2) || fdt32_ld(p+3)!=0xffffffffu) return 0;
    const char *soc_status=fdt_getprop(dt,soc,"status",&len);
    if (soc_status && !((len==3 && !memcmp(soc_status,"ok",3)) || (len==5 && !memcmp(soc_status,"okay",5)))) return 0;
    if (!soc_status && len!=-FDT_ERR_NOTFOUND) return 0;
    n=fdt_path_offset(dt,"/soc/sdhci@7824900");
    if (n<0 || fdt_parent_offset(dt,n)!=soc || fdt_node_check_compatible(dt,n,"qcom,sdhci-msm")) return 0;
    const char *status=fdt_getprop(dt,n,"status",&len);
    if (!status || !((len==3 && !memcmp(status,"ok",3)) || (len==5 && !memcmp(status,"okay",5)))) return 0;
    static const char names[]="hc_mem\0core_mem\0cmdq_mem";
    const char *actual=fdt_getprop(dt,n,"reg-names",&len);
    if (!actual || len!=(int)sizeof(names) || memcmp(actual,names,sizeof(names))) return 0;
    p=fdt_getprop(dt,n,"reg",&len);
    static const unsigned expected[]={0x07824900,0x500,0x07824000,0x800,0x07824e00,0x200};
    if (!p || len!=24) return 0;
    for (unsigned i=0;i<6;i++) if (fdt32_ld(p+i)!=expected[i]) return 0;
    /* HC mode is in core_mem, not the HC register bank. When disabled,
     * do not touch the HC bank, whose access may no longer be supported. */
    if (!read32(context,0x07824078ULL,&out->core_mode)) return 0;
    out->flags=PBAM_SD_CORE_VALID;
    if (!(out->core_mode&1)) return 1;
    out->flags|=PBAM_SD_HC_ENABLED;
    if (!read32(context,0x07824924ULL,&out->present_state)) return 0;
    out->flags|=PBAM_SD_PRESENT_VALID;
    return 1;
}
