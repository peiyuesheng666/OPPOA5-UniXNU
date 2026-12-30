/* Isolated bridge. No physical access unless a future reviewed caller supplies it. */
#if defined(PBAM_DEBUG_GUARD) && defined(PBAM_WARM_ROUTE_EXPERIMENT)
#include "WarmPonAdapter.h"
enum { MAX_POLLS=1000000 };
int PbamWarmCounterDelay(void *ctx,unsigned us) {
    WarmClock *clock=ctx;
    uint64_t hz,start,now;
    if (!clock || !clock->frequency || !clock->counter ||
        !clock->max_polls || clock->max_polls>MAX_POLLS || us>1000)
        return PON_BAD_ARG;
    int r=clock->frequency(clock->ctx,&hz);
    if (r) return r;
    /* Conservative implementation range, not a measured device property. */
    if (!hz || hz>1000000000ULL) return PON_UNSUPPORTED;
    if ((r=clock->counter(clock->ctx,&start))) return r;
    if (!us) return PON_OK;
    uint64_t ticks=(hz*us+999999ULL)/1000000ULL;
    for (unsigned i=0;i<clock->max_polls;i++) {
        if ((r=clock->counter(clock->ctx,&now))) return r;
        uint64_t elapsed=now-start;
        if (elapsed>=(1ULL<<63)) return PON_BAD_ARG;
        if (elapsed>=ticks) return PON_OK;
    }
    return PON_TIMEOUT;
}
typedef struct { const PonIo *bus; WarmClock *clock; unsigned channel,sid; } Link;
static int read8(void *ctx,unsigned off,unsigned *value) {
    Link *l=ctx;
    if (off!=1 && off!=5 && off!=0x5a && off!=0x5b && off!=0x8f) return PON_BAD_ARG;
    if (l->sid==2 && off==0x8f) return PON_BAD_ARG;
    return PonReadByte(l->bus,l->channel,l->sid,8,off,value);
}
static int write8(void *ctx,unsigned off,unsigned value) {
    Link *l=ctx;
    if (off!=0x5a && off!=0x5b && off!=0x8f) return PON_BAD_ARG;
    if (l->sid==2 && off==0x8f) return PON_BAD_ARG;
    return PonWriteByte(l->bus,l->channel,l->sid,8,off,value);
}
static int delay(void *ctx,unsigned us) {
    return PbamWarmCounterDelay(((Link *)ctx)->clock,us);
}
static int prepare(const PonIo *bus,WarmClock *clock,WarmResult *result,unsigned sid) {
    if (!result) return PON_BAD_ARG;
    *result=(WarmResult){0};
    int r=PbamWarmCounterDelay(clock,0);
    if (r) {result->cause=r;return r;}
    unsigned channel=0;
    r=PonFindChannel(bus,sid,8,&channel);
    if (r) {result->cause=r;return r;}
    Link link={bus,clock,channel,sid};
    WarmIo io;
    io.ctx=&link;
    io.read8=read8;
    io.write8=write8;
    io.delay_us=delay;
    return sid==0 ? PbamPreparePrimaryWarmRecovery(&io,result) : PbamPrepareSecondaryWarmReset(&io,result);
}
int PbamPrepareWarmViaPon(const PonIo *bus,WarmClock *clock,WarmResult *result) {
    return prepare(bus,clock,result,0);
}
int PbamPrepareSecondaryWarmViaPon(const PonIo *bus,WarmClock *clock,WarmResult *result) {
    return prepare(bus,clock,result,2);
}
int PbamPrepareDualWarmViaPon(const PonIo *bus,WarmClock *clock,DualWarmResult *result) {
    if (!result) return PON_BAD_ARG;
    *result=(DualWarmResult){0};
    /* Confirm real progress of the supplied counter before disabling any PON. */
    int r=PbamWarmCounterDelay(clock,500);
    if (r) goto failed;
    unsigned channels[2],subtype,value;
    for (unsigned i=0;i<2;i++) {
        unsigned sid=i*2;
        if ((r=PonFindChannel(bus,sid,8,&channels[i]))) goto failed;
        if ((r=PonCheckWriteAccess(bus,channels[i],sid,8))) goto failed;
        if ((r=PonReadByte(bus,channels[i],sid,8,5,&subtype))) goto failed;
        if ((!i && subtype!=1 && subtype!=3) || (i && subtype!=4 && subtype!=5)) {
            r=PON_UNSUPPORTED;goto failed;
        }
        /* Snapshot readability only; commit functions reread and revalidate. */
        unsigned revision;
        if ((r=PonReadByte(bus,channels[i],sid,8,1,&revision))) goto failed;
        if ((r=PonReadByte(bus,channels[i],sid,8,0x5a,&value))) goto failed;
        if ((i || subtype!=1 || revision!=0) &&
            (r=PonReadByte(bus,channels[i],sid,8,0x5b,&value))) goto failed;
        if (!i) {
            if ((r=PonReadByte(bus,channels[i],sid,8,0x8f,&value))) goto failed;
            if (value&0xfc) {r=PON_REASON_BUSY;goto failed;}
        }
    }
    if (channels[0]==channels[1]) {r=PON_NO_CHANNEL;goto failed;}
    result->preflight_passed=1;
    r=PbamPrepareWarmViaPon(bus,clock,&result->primary);
    if (r) goto failed;
    r=PbamPrepareSecondaryWarmViaPon(bus,clock,&result->secondary);
    if (r) goto failed;
    result->may_have_changed=1;result->completed=1;result->cause=PON_OK;
    return PON_OK;
failed:
    result->may_have_changed=result->primary.may_have_changed|result->secondary.may_have_changed;
    result->cause=r;
    return r;
}
#endif
