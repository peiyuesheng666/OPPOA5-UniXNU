#ifdef PBAM_DEBUG_GUARD
#include <libfdt.h>
#include "DebugGuard.h"
/* A35 timer geometry, k4.19 watchdog_v2.c default frequency (not measured).
 * No periodic pet: a stuck guest must not extend the deadline. */
enum { WDT=0xb017000, RESET=4, ENABLE=8, BARK=16, BITE=20, HZ=32765 };
static int cell(const void *dt, int node, const char *key, unsigned value) {
    int len;
    const fdt32_t *p=fdt_getprop(dt,node,key,&len);
    return p && len==4 && fdt32_to_cpu(*p)==value;
}
/* Require the primary PM8953 reset controller, never the SID2 companion. */
static int no_warm_override(const void *dt,int node) {
    int len;
    /* The experiment implements type=1 and no auxiliary RESIN reset path.
     * Do not silently ignore a device-tree policy that changes either. */
    if (fdt_getprop(dt,node,"qcom,warm-reset-poweroff-type",&len) || len!=-FDT_ERR_NOTFOUND) return 0;
    if (fdt_getprop(dt,node,"qcom,resin-pon-reset",&len) || len!=-FDT_ERR_NOTFOUND) return 0;
    return 1;
}
static int pon_layout(const void *dt) {
    int bus=fdt_path_offset(dt,"/soc/qcom,spmi@200f000"), len;
    if (bus<0 || fdt_node_check_compatible(dt,bus,"qcom,spmi-pmic-arb") ||
        !cell(dt,bus,"qcom,ee",0) || !cell(dt,bus,"qcom,channel",0)) return 0;
    const fdt32_t *r=fdt_getprop(dt,bus,"reg",&len);
    if (!r || len!=40 || fdt_stringlist_search(dt,bus,"reg-names","core")!=0 ||
        fdt_stringlist_search(dt,bus,"reg-names","chnls")!=1 ||
        fdt_stringlist_search(dt,bus,"reg-names","obsrvr")!=2 ||
        fdt_stringlist_search(dt,bus,"reg-names","cnfg")!=4 ||
        fdt32_to_cpu(r[8])!=0x200a000 || fdt32_to_cpu(r[9])!=0x2100 ||
        fdt32_to_cpu(r[0])!=0x200f000 || fdt32_to_cpu(r[1])!=4096 ||
        fdt32_to_cpu(r[2])!=0x2400000 || fdt32_to_cpu(r[3])!=0x800000 ||
        fdt32_to_cpu(r[4])!=0x2c00000 || fdt32_to_cpu(r[5])!=0x800000) return 0;
    /* SID2 participates in reset sequencing but must not own the reason. */
    int aux=fdt_subnode_offset(dt,bus,"qcom,pmi632@2");
    if (aux<0 || fdt_node_check_compatible(dt,aux,"qcom,spmi-pmic")) return 0;
    r=fdt_getprop(dt,aux,"reg",&len);
    if (!r || len!=8 || fdt32_to_cpu(r[0])!=2 || r[1]) return 0;
    int secondary=fdt_subnode_offset(dt,aux,"qcom,power-on@800");
    if (secondary<0 || !no_warm_override(dt,secondary) || fdt_node_check_compatible(dt,secondary,"qcom,qpnp-power-on") ||
        !fdt_getprop(dt,secondary,"qcom,secondary-pon-reset",&len) || len ||
        !fdt_getprop(dt,secondary,"qcom,ps-hold-hard-reset-disable",&len) || len ||
        fdt_getprop(dt,secondary,"qcom,system-reset",&len) || len!=-FDT_ERR_NOTFOUND) return 0;
    r=fdt_getprop(dt,secondary,"reg",&len);
    if (!r || len!=8 || fdt32_to_cpu(r[0])!=0x800 || fdt32_to_cpu(r[1])!=256) return 0;
    int pm=fdt_subnode_offset(dt,bus,"qcom,pm8953@0");
    if (pm<0 || fdt_node_check_compatible(dt,pm,"qcom,spmi-pmic")) return 0;
    r=fdt_getprop(dt,pm,"reg",&len);
    if (!r || len!=8 || r[0] || r[1]) return 0;
    int pon=fdt_subnode_offset(dt,pm,"qcom,power-on@800");
    if (pon<0 || !no_warm_override(dt,pon) || fdt_node_check_compatible(dt,pon,"qcom,qpnp-power-on") ||
        !fdt_getprop(dt,pon,"qcom,system-reset",&len) || len ||
        !fdt_getprop(dt,pon,"qcom,store-hard-reset-reason",&len) || len) return 0;
    r=fdt_getprop(dt,pon,"reg",&len);
    return r && len==8 && fdt32_to_cpu(r[0])==0x800 && fdt32_to_cpu(r[1])==256;
}
int PbamArmDebugGuard(const void *dt, unsigned length, const GuardIo *io) {
    if (!io || !io->prearm_recovery || !io->reset_to_recovery || !io->verify_recovery_contract || !io->read32 || !io->write32 ||
        !dt || fdt_check_full(dt,length) || !pon_layout(dt)) return 0;
    int psci=fdt_path_offset(dt,"/psci"), plen;
    if (psci<0 || (fdt_node_check_compatible(dt,psci,"arm,psci-1.0") &&
        fdt_node_check_compatible(dt,psci,"arm,psci-0.2"))) return 0;
    const char *method=fdt_getprop(dt,psci,"method",&plen);
    if (!method || plen!=4 || __builtin_memcmp(method,"smc",4)) return 0;
    int n=fdt_path_offset(dt,"/soc/qcom,wdt@b017000"), len;
    if (n<0 || fdt_node_check_compatible(dt,n,"qcom,msm-watchdog") ||
        fdt_getprop(dt,n,"status",&len) || len!=-FDT_ERR_NOTFOUND ||
        !cell(dt,n,"qcom,bark-time",20000) || !cell(dt,n,"qcom,pet-time",10000) ||
        !fdt_getprop(dt,n,"qcom,wakeup-enable",&len) || len!=0) return 0;
    const fdt32_t *reg=fdt_getprop(dt,n,"reg",&len);
    if (!reg || len!=8 || fdt32_to_cpu(reg[0])!=WDT || fdt32_to_cpu(reg[1])!=4096) return 0;
    unsigned v;
    if (!io->verify_recovery_contract() || !io->read32(WDT+ENABLE,&v) || v) return 0;
    const unsigned pairs[][2]={{BARK,PBAM_GUARD_BARK_SECONDS*HZ},{BITE,PBAM_GUARD_BITE_SECONDS*HZ},{ENABLE,3}};
    for (unsigned i=0;i<3;i++) {
        if (pairs[i][0]==ENABLE && !io->prearm_recovery()) return 0;
        unsigned addr=WDT+pairs[i][0], expected=pairs[i][1];
        if (!io->write32(addr,expected)) {
            /* A failed ENABLE write is ambiguous: the timer may be armed.
             * Request bounded recovery immediately; never retry this guard. */
            if (pairs[i][0]==ENABLE) (void)io->reset_to_recovery();
            return 0;
        }
        if (!io->read32(addr,&v) || v!=expected) {
            /* ENABLE may be live despite a failed readback. */
            if (pairs[i][0]==ENABLE) (void)io->reset_to_recovery();
            return 0;
        }
    }
    if (!io->write32(WDT+RESET,1)) {
        (void)io->reset_to_recovery();
        return 0;
    }
    return 1;
}
#endif
