/* Local producer-side policy for the documented Mu-Silicium FDT handoff.
 * No physical dereference of initrd, no MMIO, no allocator/loader side effects.
 */
#include "StandardPayload.h"
#include <libfdt.h>
static int valid(Span r) { return r.base && r.end>r.base; }
static int overlap(Span a, Span b) { return a.base<b.end && b.base<a.end; }
static int push(Span *ranges, unsigned *used, unsigned limit, Phys base, Phys size) {
    if (*used>=limit || !size || base+size<=base) return 0;
    ranges[(*used)++]=(Span){base,base+size}; return 1;
}
static int cells22(const void *dt,int node) {
    return fdt_address_cells(dt,node)==2 && fdt_size_cells(dt,node)==2;
}
static int address(const void *dt,int node,const char *name,Phys *out) {
    int len;const void *p=fdt_getprop(dt,node,name,&len);
    if (!p || (len!=4 && len!=8)) return 0;
    *out=len==4?fdt32_ld(p):fdt64_ld(p);return 1;
}
enum PbamPayloadResult PbamPlanStandardPayload(const void *dt,unsigned length,
    Phys fdt_phys,Span owned,const Span *live,unsigned count,PbamPayloadPlan *out) {
    Span banks[16],busy[192];unsigned nb=0,used=0;
    if (!out) return PBAM_PAYLOAD_ARGUMENT;
    *out=(PbamPayloadPlan){0};
    if (!dt || length<sizeof(struct fdt_header) || length>0x200000 ||
        !fdt_phys || (fdt_phys&7) || fdt_phys>=0x100000000ULL ||
        !valid(owned) || owned.end>0x100000000ULL ||
        ((owned.base|owned.end)&4095) || !live || !count || count>64)
        return PBAM_PAYLOAD_ARGUMENT;
    if (fdt_check_full(dt,length) || !cells22(dt,0)) return PBAM_PAYLOAD_FDT;
    Phys dtbytes=fdt_totalsize(dt);
    if (fdt_phys+dtbytes<=fdt_phys || fdt_phys+dtbytes>0x100000000ULL) return PBAM_PAYLOAD_FDT;
    Span tree={fdt_phys,fdt_phys+dtbytes};
    Phys start,end;int chosen=fdt_path_offset(dt,"/chosen");
    if (chosen<0 || !address(dt,chosen,"linux,initrd-start",&start) ||
        !address(dt,chosen,"linux,initrd-end",&end) || !start || end<=start ||
        end-start>0x10000000 || ((end-start)&511)) return PBAM_PAYLOAD_INITRD;
    /* Require exact whole sectors, unlike a different board's round-up policy.
     * Page padding also needs exclusive ownership; never read beyond source. */
    if (end>~(Phys)0-4095) return PBAM_PAYLOAD_INITRD;
    Span payload={start&~(Phys)4095,(end+4095)&~(Phys)4095};
    if (payload.base<owned.base || payload.end>owned.end) return PBAM_PAYLOAD_OWNER;
    if (overlap(payload,tree)) return PBAM_PAYLOAD_CONFLICT;
    for (unsigned i=0;i<count;i++)
        if (!valid(live[i]) || !push(busy,&used,192,live[i].base,live[i].end-live[i].base))
            return PBAM_PAYLOAD_LIVE;
    if (!push(busy,&used,192,tree.base,dtbytes) ||
        !push(busy,&used,192,0xffc00000ULL,0x400000)) return PBAM_PAYLOAD_LIVE;
    int memory=fdt_path_offset(dt,"/memory"),len;
    const fdt64_t *reg=memory<0?0:fdt_getprop(dt,memory,"reg",&len);
    if (!reg || len<=0 || len%16) return PBAM_PAYLOAD_BANKS;
    for (int i=0;i<len/8;i+=2)
        if (!push(banks,&nb,16,fdt64_ld(reg+i),fdt64_ld(reg+i+1))) return PBAM_PAYLOAD_BANKS;
    for (unsigned i=0;i<nb;i++) for (unsigned j=0;j<i;j++)
        if (overlap(banks[i],banks[j])) return PBAM_PAYLOAD_BANKS;
    int n=fdt_num_mem_rsv(dt);
    if (n<0 || n>96) return PBAM_PAYLOAD_RESERVED;
    for (int i=0;i<n;i++) {
        uint64_t base,size;
        if (fdt_get_mem_rsv(dt,i,&base,&size) || !size || base+size<=base)
            return PBAM_PAYLOAD_RESERVED;
        /* An exact reservation of these pages is normal initrd protection;
         * NOT evidence establishing Owned, and not a blanket containing hole. */
        if (base==payload.base && size==payload.end-payload.base) continue;
        if (!push(busy,&used,192,base,size)) return PBAM_PAYLOAD_RESERVED;
    }
    int root=fdt_path_offset(dt,"/reserved-memory"),node;
    if (root<0 || !cells22(dt,root) || !fdt_getprop(dt,root,"ranges",&len) || len)
        return PBAM_PAYLOAD_RESERVED;
    fdt_for_each_subnode(node,dt,root) {
        reg=fdt_getprop(dt,node,"reg",&len);
        if (reg) {
            if (len<=0 || len%16) return PBAM_PAYLOAD_RESERVED;
            for (int i=0;i<len/8;i+=2)
                if (!push(busy,&used,192,fdt64_ld(reg+i),fdt64_ld(reg+i+1)))
                    return PBAM_PAYLOAD_RESERVED;
        } else {
            /* As in Handoff.c, size-only pools are requests for later Linux
             * allocation, not a physical reservation. Live must list any
             * actual earlier allocations. Unknown/malformed forms are refused. */
            Phys size;
            if (len!=-FDT_ERR_NOTFOUND || !address(dt,node,"size",&size) || !size)
                return PBAM_PAYLOAD_RESERVED;
        }
    }
    if (node!=-FDT_ERR_NOTFOUND) return PBAM_PAYLOAD_RESERVED;
    if (!PbamCandidateFits(payload.base,payload.end-payload.base,banks,nb,busy,used))
        return PBAM_PAYLOAD_CONFLICT;
    *out=(PbamPayloadPlan){fdt_phys,dtbytes,start,end-start,payload.base,payload.end-payload.base};
    return PBAM_PAYLOAD_OK;
}
