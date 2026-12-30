#include "BootCarrierReclaim.h"
#define PAGE 4096ULL
#define LIMIT 0x100000000ULL
static int valid(Span s) {
    return s.base && s.base<s.end && s.end<=LIMIT;
}
enum PbamCarrierReclaimResult PbamPlanBootCarrierReclaim(Span image,
    Phys initialized_bytes,const Span *live,unsigned count,
    PbamCarrierReclaimPlan *out) {
    if(!out)return PBAM_CARRIER_ARGUMENT;
    *out=(PbamCarrierReclaimPlan){0};
    if(!valid(image) || image.base<0x10000000ULL ||
       ((image.base|image.end)&(PAGE-1)) ||
       image.end-image.base>0x20000000ULL || !live || !count ||
       count>PBAM_CARRIER_MAX_LIVE)return PBAM_CARRIER_ARGUMENT;
    if(!initialized_bytes || initialized_bytes>image.end-image.base)
        return PBAM_CARRIER_COPY_RANGE;
    for(unsigned i=0;i<count;i++)if(!valid(live[i]))
        return PBAM_CARRIER_LIVE_RANGE;
    PbamCarrierReclaimPlan plan={0};
    Phys end=image.base+(initialized_bytes&~(PAGE-1));
    plan.initialized_pages=(Span){image.base,end};
    for(Phys cursor=image.base;cursor<end;) {
        Phys next=end,covered=cursor;
        for(unsigned i=0;i<count;i++) {
            Phys a=live[i].base&~(PAGE-1);
            Phys b=(live[i].end+PAGE-1)&~(PAGE-1);
            if(a<=cursor && b>covered)covered=b;
            if(a>cursor && a<next)next=a;
        }
        if(covered>cursor) {
            cursor=covered<end?covered:end;
        } else {
            /* At most one free run before each of count retained intervals. */
            if(plan.count>=PBAM_CARRIER_MAX_RUNS)return PBAM_CARRIER_ARGUMENT;
            plan.runs[plan.count++]=(Span){cursor,next};
            plan.bytes+=next-cursor;
            cursor=next;
        }
    }
    *out=plan;return PBAM_CARRIER_OK;
}
