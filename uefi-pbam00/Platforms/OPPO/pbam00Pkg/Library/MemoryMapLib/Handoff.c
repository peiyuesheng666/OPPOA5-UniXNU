#include "Handoff.h"
#include <libfdt.h>

/* Only the A35 two-address-cell, two-size-cell binding is supported. */
static int two_cells(const void *dt, int node) {
    return fdt_address_cells(dt,node)==2 && fdt_size_cells(dt,node)==2;
}
static int board_ok(const void *dt) {
    int len;
    const fdt32_t *id = fdt_getprop(dt,0,"qcom,board-id",&len);
    if (!id || len!=12 || fdt32_ld(id)!=11 || fdt32_ld(id+1)!=1) return 0;
    unsigned board = fdt32_ld(id+2);
    if (board!=0x466f && board!=0x46fb) return 0;
    id = fdt_getprop(dt,0,"qcom,msm-id",&len);
    if (!id || len!=8 || fdt32_ld(id)!=0x152 || fdt32_ld(id+1)!=0) return 0;
    id = fdt_getprop(dt,0,"qcom,pmic-id",&len);
    if (!id || len!=16 || fdt32_ld(id)!=0x10016 || fdt32_ld(id+1)!=0x25 ||
        fdt32_ld(id+2) || fdt32_ld(id+3)) return 0;
    const char *soc=fdt_getprop(dt,0,"qcom,msm-name",&len);
    int soc_named = soc && len==7 && !memcmp(soc,"SDM450",7);
    const char *pmic=fdt_getprop(dt,0,"qcom,pmic-name",&len);
    int pmic_named = pmic && len==7 && !memcmp(pmic,"PMI632",7);
    /* Runtime-exported PBAM00 QRD FDT omits both optional human-readable
     * names. Permit only that exact QRD/board-ID form; mandatory numeric IDs
     * and the SPMI/GIC topology remain checked. */
    int retail_qrd = board==18031 && !fdt_node_check_compatible(dt,0,"qcom,qrd");
    if (!((soc_named && pmic_named) || (retail_qrd && !soc && !pmic))) return 0;
    if (!retail_qrd && fdt_node_check_compatible(dt,0,"qcom,sdm450")) return 0;
    int gic=fdt_node_offset_by_compatible(dt,-1,"qcom,msm-qgic2");
    int rlen;
    const fdt32_t *r=gic<0 ? NULL : fdt_getprop(dt,gic,"reg",&rlen);
    int socnode=fdt_path_offset(dt,"/soc");
    return r && rlen==16 && socnode>=0 && fdt_parent_offset(dt,gic)==socnode && fdt_address_cells(dt,socnode)==1 &&
           fdt_size_cells(dt,socnode)==1 && fdt32_ld(r)==0x0b000000 && fdt32_ld(r+1)==0x1000 &&
           fdt32_ld(r+2)==0x0b002000 && fdt32_ld(r+3)==0x1000;
}
static int add(Span *list, unsigned *used, unsigned limit, Phys start, Phys bytes) {
    if (*used>=limit || start+bytes<=start) return 0;
    list[(*used)++] = (Span){start,start+bytes};
    return 1;
}
static int regs(const void *dt,int node,Span *list,unsigned *used,unsigned limit) {
    int len;
    const fdt64_t *p=fdt_getprop(dt,node,"reg",&len);
    if (!p || len<=0 || len%16) return 0;
    for (int i=0;i<len/8;i+=2)
        if (!add(list,used,limit,fdt64_ld(p+i),fdt64_ld(p+i+1))) return 0;
    return 1;
}
static int address(const void *dt,int node,const char *key,Phys *out) {
    int len;
    const void *p=fdt_getprop(dt,node,key,&len);
    if (!p || (len!=4 && len!=8)) return 0;
    *out = len==4 ? fdt32_ld(p) : fdt64_ld(p);
    return 1;
}
enum PbamResult PbamCheckHandoff(const void *dt,unsigned length,Phys fdt_phys,
                                 const Span *live,unsigned count,Phys base,Phys size) {
    Span banks[16], busy[96];
    unsigned nb=0, used=0;
    if (!dt || length<sizeof(struct fdt_header) || fdt_check_full(dt,length) || !two_cells(dt,0)) return PBAM_FDT;
    if (!board_ok(dt)) return PBAM_BOARD;
    /* The recorded Linux resource map ends at 0xffbfffff despite
     * /memory/reg extending to 4 GiB. Never offer that tail to UEFI. */
    if (!add(busy,&used,96,0xffc00000ULL,0x400000)) return PBAM_RESERVED;
    int mem=fdt_path_offset(dt,"/memory");
    if (mem<0 || !regs(dt,mem,banks,&nb,16)) return PBAM_BANKS;
    for (unsigned i=0;i<nb;i++)
        for (unsigned j=0;j<i;j++)
            if (banks[i].base<banks[j].end && banks[j].base<banks[i].end) return PBAM_BANKS;
    if (!live || !count || count>96 || !fdt_phys || !add(busy,&used,96,fdt_phys,fdt_totalsize(dt))) return PBAM_LIVE;
    for (unsigned i=0;i<count;i++) {
        if (live[i].end<=live[i].base || !add(busy,&used,96,live[i].base,live[i].end-live[i].base)) return PBAM_LIVE;
    }
    int n=fdt_num_mem_rsv(dt);
    if (n<0) return PBAM_RESERVED;
    for (int i=0;i<n;i++) {
        uint64_t a,b;
        if (fdt_get_mem_rsv(dt,i,&a,&b) || !add(busy,&used,96,a,b)) return PBAM_RESERVED;
    }
    int root=fdt_path_offset(dt,"/reserved-memory"),len,node;
    if (root<0 || !two_cells(dt,root) || !fdt_getprop(dt,root,"ranges",&len) || len) return PBAM_RESERVED;
    fdt_for_each_subnode(node,dt,root) {
        if (fdt_getprop(dt,node,"reg",&len)) {
            if (!regs(dt,node,busy,&used,96)) return PBAM_RESERVED;
        } else {
            /* A size-only pool has not been allocated by Linux yet. Any
             * previously allocated pools must also be provided via live. */
            Phys bytes;
            if (len!=-FDT_ERR_NOTFOUND || !address(dt,node,"size",&bytes) || !bytes) return PBAM_RESERVED;
        }
    }
    if (node!=-FDT_ERR_NOTFOUND) return PBAM_RESERVED;
    Phys start,end;
    int chosen=fdt_path_offset(dt,"/chosen");
    if (chosen<0 || !address(dt,chosen,"linux,initrd-start",&start) ||
        !address(dt,chosen,"linux,initrd-end",&end) || !start || end<=start ||
        !add(busy,&used,96,start,end-start)) return PBAM_INITRD;
    return PbamCandidateFits(base,size,banks,nb,busy,used) ? PBAM_OK : PBAM_CONFLICT;
}
