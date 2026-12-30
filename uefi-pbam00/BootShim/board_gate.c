// A35 pre-copy gate only. No default hardware backend and no QEMU RAM test.
#include <libfdt.h>
#include "Handoff.h"
#include "BoardLayout.h"
#include "DebugGuard.h"
#include "Fv.h"
int PbamBoardValidate(const void *dt,unsigned length,Phys dt_addr,const Span *live,
                  unsigned count,const unsigned char *fv,unsigned size) {
    if (size!=SEC_FV_SIZE || !fv || !fv_valid(fv,size) || !dt_addr || (dt_addr&7) ||
        !length || length>0x200000 || PbamCheckHandoff(dt,length,dt_addr,live,count,
            SEC_FV_BASE,SEC_TOP-SEC_FV_BASE)!=PBAM_OK) return 0;
    int len;
    const fdt32_t *id=fdt_getprop(dt,0,"qcom,board-id",&len);
    if (!id || len!=12 || fdt32_ld(id+2)!=18031) return 0;
    return 1;
}
