#pragma once
/* PBAM00 bounded legacy SDCC observation, not DMA clearance or a RAM grant.
 * No hardware accessor here. Caller must establish clocks/MMIO ordering and
 * retain the already-armed recovery guard. A bus stall may not be recoverable.
 * Never reads FIFO/data, HC/ADMA/CMDQ banks, and never writes registers/cards.
 */
#include <libfdt.h>
#include <string.h>
typedef int (*PbamSdccLegacyRead32)(void *, unsigned long long, unsigned *);
typedef struct { unsigned core_mode, data_ctl, status, data_count; } PbamSdccLegacyFrame;
typedef struct { PbamSdccLegacyFrame frames[2]; unsigned read_mask, flags; } PbamSdccLegacySample;
#define PBAM_SDCC_LEGACY_COMPLETE 1u
#define PBAM_SDCC_LEGACY_STABLE 2u
/* Conservative sampled bit pattern only; no guarantee about bus/DML/BAM/ADM. */
#define PBAM_SDCC_LEGACY_IDLE_BITS_OBSERVED 4u
#define PBAM_SDCC_LEGACY_ENABLE_MASK 0x9u
#define PBAM_SDCC_LEGACY_ACTIVE_MASK 0x3800u
#define PBAM_SDCC_LEGACY_EMPTY_MASK 0xc0000u
#define PBAM_SDCC_LEGACY_AVAILABLE_MASK 0x300000u
enum {
    PBAM_SDCC_LEGACY_OK=1, PBAM_SDCC_LEGACY_BAD_ARGUMENT=-1,
    PBAM_SDCC_LEGACY_BAD_FDT=-2, PBAM_SDCC_LEGACY_READ_FAILED=-3,
    PBAM_SDCC_LEGACY_HC_ENABLED=-4, PBAM_SDCC_LEGACY_ONES_VALUE=-7,
    PBAM_SDCC_LEGACY_UNSTABLE=-8
};
static int PbamSdccLegacyEnabled(const void *dt, int n, int required) {
    int len; const char *p=fdt_getprop(dt,n,"status",&len);
    return p ? ((len==3 && !memcmp(p,"ok",3)) || (len==5 && !memcmp(p,"okay",5))) :
               (!required && len==-FDT_ERR_NOTFOUND);
}
static int PbamSdccLegacyWords(const void *dt,int n,const char *key,
                                const unsigned *values,unsigned count) {
    int len; const fdt32_t *p=fdt_getprop(dt,n,key,&len);
    if (!p || len!=(int)(count*4)) return 0;
    for (unsigned i=0;i<count;++i) if (fdt32_ld(p+i)!=values[i]) return 0;
    return 1;
}
static int PbamSdccLegacyChild(const void *dt,int parent,const char *name) {
    int n,found=-1;
    fdt_for_each_subnode(n,dt,parent) {
        int len; const char *p=fdt_get_name(dt,n,&len);
        if (p && len==(int)strlen(name) && !memcmp(p,name,(unsigned)len)) {
            if (found>=0) return -1;
            found=n;
        }
    }
    return n==-FDT_ERR_NOTFOUND ? found : -1;
}
static int PbamSdccLegacySelect(const void *dt,unsigned bytes) {
    static const unsigned one[]={1},two[]={2},board[]={11,1,18031},msm[]={338,0};
    static const unsigned ranges[]={0,0,0,0xffffffffu};
    static const unsigned reg[]={0x07824900,0x500,0x07824000,0x800,0x07824e00,0x200};
    static const char names[]="hc_mem\0core_mem\0cmdq_mem",compat[]="qcom,sdhci-msm";
    if (!dt || bytes<sizeof(struct fdt_header) || bytes>0x200000 ||
        fdt_check_full(dt,bytes) || !PbamSdccLegacyEnabled(dt,0,0) ||
        !PbamSdccLegacyWords(dt,0,"#address-cells",two,1) ||
        !PbamSdccLegacyWords(dt,0,"#size-cells",two,1) ||
        !PbamSdccLegacyWords(dt,0,"qcom,board-id",board,3) ||
        !PbamSdccLegacyWords(dt,0,"qcom,msm-id",msm,2)) return 0;
    int soc=PbamSdccLegacyChild(dt,0,"soc");
    if (soc<0 || !PbamSdccLegacyEnabled(dt,soc,0) ||
        !PbamSdccLegacyWords(dt,soc,"#address-cells",one,1) ||
        !PbamSdccLegacyWords(dt,soc,"#size-cells",one,1) ||
        !PbamSdccLegacyWords(dt,soc,"ranges",ranges,4)) return 0;
    int n=PbamSdccLegacyChild(dt,soc,"sdhci@7824900"),len;
    if (n<0 || !PbamSdccLegacyEnabled(dt,n,1) ||
        !PbamSdccLegacyWords(dt,n,"reg",reg,6)) return 0;
    const void *p=fdt_getprop(dt,n,"compatible",&len);
    if (!p || len!=(int)sizeof(compat) || memcmp(p,compat,sizeof(compat))) return 0;
    p=fdt_getprop(dt,n,"reg-names",&len);
    return p && len==(int)sizeof(names) && !memcmp(p,names,sizeof(names));
}
static int PbamSdccLegacyIdleBits(const PbamSdccLegacyFrame *f) {
    return !(f->core_mode&1u) && !(f->data_ctl&PBAM_SDCC_LEGACY_ENABLE_MASK) &&
        !(f->status&PBAM_SDCC_LEGACY_ACTIVE_MASK) &&
        (f->status&PBAM_SDCC_LEGACY_EMPTY_MASK)==PBAM_SDCC_LEGACY_EMPTY_MASK &&
        !(f->status&PBAM_SDCC_LEGACY_AVAILABLE_MASK) && !f->data_count;
}
static int PbamSdccLegacyRead(PbamSdccLegacyRead32 read32,void *context,
    unsigned long long address,unsigned index,unsigned *destination,PbamSdccLegacySample *out) {
    unsigned value=0;
    if (read32(context,address,&value)!=1) return PBAM_SDCC_LEGACY_READ_FAILED;
    *destination=value;out->read_mask|=1u<<index;
    return value==0xffffffffu ? PBAM_SDCC_LEGACY_ONES_VALUE : PBAM_SDCC_LEGACY_OK;
}
static int PbamSdccLegacySnapshot(const void *dt,unsigned bytes,
    PbamSdccLegacyRead32 read32,void *context,PbamSdccLegacySample *out) {
    if (!out) return PBAM_SDCC_LEGACY_BAD_ARGUMENT;
    memset(out,0,sizeof(*out));
    if (!read32) return PBAM_SDCC_LEGACY_BAD_ARGUMENT;
    if (!PbamSdccLegacySelect(dt,bytes)) return PBAM_SDCC_LEGACY_BAD_FDT;
    for (unsigned i=0;i<2;++i) {
        PbamSdccLegacyFrame *f=&out->frames[i];
        int code=PbamSdccLegacyRead(read32,context,0x07824078ULL,4*i,&f->core_mode,out);
        if (code!=PBAM_SDCC_LEGACY_OK) return code;
        /* Legacy bank interpretation is unsupported while HC mode is set. */
        if (f->core_mode&1u) return PBAM_SDCC_LEGACY_HC_ENABLED;
        code=PbamSdccLegacyRead(read32,context,0x0782402cULL,4*i+1,&f->data_ctl,out);
        if (code!=PBAM_SDCC_LEGACY_OK) return code;
        code=PbamSdccLegacyRead(read32,context,0x07824034ULL,4*i+2,&f->status,out);
        if (code!=PBAM_SDCC_LEGACY_OK) return code;
        code=PbamSdccLegacyRead(read32,context,0x07824030ULL,4*i+3,&f->data_count,out);
        if (code!=PBAM_SDCC_LEGACY_OK) return code;
    }
    out->flags=PBAM_SDCC_LEGACY_COMPLETE;
    const PbamSdccLegacyFrame *a=&out->frames[0],*b=&out->frames[1];
    if (a->core_mode!=b->core_mode || a->data_ctl!=b->data_ctl ||
        a->status!=b->status || a->data_count!=b->data_count) return PBAM_SDCC_LEGACY_UNSTABLE;
    out->flags|=PBAM_SDCC_LEGACY_STABLE;
    if (PbamSdccLegacyIdleBits(a) && PbamSdccLegacyIdleBits(b))
        out->flags|=PBAM_SDCC_LEGACY_IDLE_BITS_OBSERVED;
    return PBAM_SDCC_LEGACY_OK;
}
