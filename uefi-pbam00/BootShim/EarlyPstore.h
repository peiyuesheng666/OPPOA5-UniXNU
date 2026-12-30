#pragma once
#if !defined(PBAM_DEBUG_GUARD) || !defined(PBAM_ROUTE_PROBE)
#error Test route only
#endif
#include <libfdt.h>
/* Each empty slot is written once; this is not a SEC/DXE streaming writer.
 * The caller must already validate board identity, physical ownership and
 * absence of overlap with the live FDT/Shim. It must not assume persistence. */
static int early_size(const void *dt, int node, const char *key,
                      unsigned long long *out, int optional) {
    int len;
    const void *p=fdt_getprop(dt,node,key,&len);
    if (!p) {
        if (!optional || len!=-FDT_ERR_NOTFOUND) return 0;
        *out=0; return 1;
    }
    if (len==4) *out=fdt32_ld(p);
    else if (len==8) *out=fdt64_ld(p);
    else return 0;
    return 1;
}
static int early_enabled(const void *dt, int node) {
    int len;
    const char *p=fdt_getprop(dt,node,"status",&len);
    return (!p && len==-FDT_ERR_NOTFOUND) ||
           (p && ((len==3 && !__builtin_memcmp(p,"ok",3)) ||
                  (len==5 && !__builtin_memcmp(p,"okay",5))));
}
/* Resolve this boot's exact untranslated, ECC-free dmesg region.
 * No fixed ramoops address and no overwriting a previously occupied slot. */
static int early_layout_min(const void *dt, unsigned length,
                        unsigned long long *base, unsigned records) {
    int root, n, found=0, len;
    unsigned long long selected=0;
    if (!records || records>8 || !dt || !base || length<sizeof(struct fdt_header) || length>0x200000 ||
        fdt_check_full(dt,length)) return 0;
    root=fdt_path_offset(dt,"/reserved-memory");
    if (root<0 || !early_enabled(dt,root) ||
        fdt_address_cells(dt,root)!=2 || fdt_size_cells(dt,root)!=2 ||
        !fdt_getprop(dt,root,"ranges",&len) || len) return 0;
    fdt_for_each_subnode(n,dt,root) {
        int namelen=0, clen=0;
        const char *name=fdt_get_name(dt,n,&namelen);
        const void *compat=fdt_getprop(dt,n,"compatible",&clen);
        int compatible=fdt_node_check_compatible(dt,n,"ramoops")==0;
        int named=name && namelen>=8 && !__builtin_memcmp(name,"ramoops@",8);
        if (!compatible && !named) continue;
        if (++found>1 || !early_enabled(dt,n) ||
            (!compatible && (compat || clen!=-FDT_ERR_NOTFOUND))) return 0;
        const fdt32_t *r=fdt_getprop(dt,n,"reg",&len);
        if (!r || len!=16) return 0;
        unsigned long long a=fdt64_ld((const fdt64_t *)r);
        unsigned long long size=fdt64_ld((const fdt64_t *)(r+2));
        if (!a || (a&4095) || size!=0x100000ULL ||
            a+size<=a || a+size>(1ULL<<32)) return 0;
        unsigned long long record,ecc,flags,console,ftrace,pmsg;
        if (!early_size(dt,n,"record-size",&record,0) || record!=0x20000ULL ||
            !early_size(dt,n,"ecc-size",&ecc,1) || ecc ||
            !early_size(dt,n,"flags",&flags,1) || (flags&~1ULL) ||
            !early_size(dt,n,"console-size",&console,1) ||
            !early_size(dt,n,"ftrace-size",&ftrace,1) ||
            !early_size(dt,n,"pmsg-size",&pmsg,1)) return 0;
        /* Reject rounding/underflow ambiguities before touching a RAM header.
         * Both archived consumers put their first dump zone at region base. */
        /* Recovery 4.9.82 uses module parameters, not absent DT values:
         * live sysfs captured console/ftrace/pmsg=4096 each. Retain at least
         * that reserved tail even if DT omits or zeroes these properties.
         * This is a conservative bound for the pinned consumer, not support
         * for arbitrary future Recovery defaults. Deployment must bind it
         * to a fresh exact consumer-parameter/hash check. */
        if (console<4096) console=4096;
        if (ftrace<4096) ftrace=4096;
        if (pmsg<4096) pmsg=4096;
        const unsigned long long parts[]={console,ftrace,pmsg};
        unsigned long long used=0;
        for (unsigned i=0;i<3;i++) {
            if (parts[i] && (parts[i]&(parts[i]-1))) return 0;
            if (parts[i]>size-used) return 0;
            used+=parts[i];
        }
        if ((size-used)/record<records) return 0;
        selected=a;
    }
    if (n!=-FDT_ERR_NOTFOUND || found!=1) return 0;
    *base=selected;
    return 1;
}
static int early_layout(const void *dt, unsigned length,
                        unsigned long long *base) {
    return early_layout_min(dt,length,base,1);
}
#ifndef PBAM_EARLY_LAYOUT_ONLY
#include "../Platforms/OPPO/pbam00Pkg/Sec/DebugPstoreRecord.h"

#endif /* PBAM_EARLY_LAYOUT_ONLY */
