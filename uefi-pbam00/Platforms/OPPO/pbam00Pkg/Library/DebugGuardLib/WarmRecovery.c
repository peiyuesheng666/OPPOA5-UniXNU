/* Primary-PMIC warm policy experiment, linked only with an explicit experimental backend flag.
 * Policy reference: A5 ACK a5_reset.c. Does not touch secondary PON, PS_HOLD,
 * IMEM, watchdog, MMU or security state; does not issue a reset.
 */
#if defined(PBAM_DEBUG_GUARD) && defined(PBAM_WARM_ROUTE_EXPERIMENT)
#include "WarmRecovery.h"
#include "PonRecovery.h"
enum { REV=1,SUBTYPE=5,CTL=0x5a,CTL2=0x5b,REASON=0x8f,EN=0x80 };
static int read_byte(const WarmIo *io,unsigned off,unsigned *v) {
    unsigned temp=0;
    int r=io->read8(io->ctx,off,&temp);
    if (r) return r;
    if (temp>255) return PON_BAD_ARG;
    *v=temp;return PON_OK;
}
static int checked_write(const WarmIo *io,WarmResult *s,unsigned off,unsigned v) {
    unsigned got=0;
    ++s->writes_attempted;
    s->may_have_changed=1; /* The write may have landed even when status fails. */
    int r=io->write8(io->ctx,off,v);
    if (r) return r;
    r=read_byte(io,off,&got);
    if (r) return r;
    if (got!=v) return PON_READBACK;
    ++s->writes_verified;
    return PON_OK;
}
int PbamPreparePrimaryWarmRecovery(const WarmIo *io,WarmResult *s) {
    if (!s) return PON_BAD_ARG;
    *s=(WarmResult){0};
    int r=PON_BAD_ARG;
    if (!io || !io->read8 || !io->write8 || !io->delay_us) goto failed;
    if ((r=read_byte(io,SUBTYPE,&s->subtype))) goto failed;
    if (s->subtype!=1 && s->subtype!=3) { r=PON_UNSUPPORTED; goto failed; }
    if ((r=read_byte(io,REV,&s->revision))) goto failed;
    s->enable_offset=s->subtype==1 && s->revision==0 ? CTL : CTL2;
    if ((r=read_byte(io,REASON,&s->original_reason))) goto failed;
    if (s->original_reason&0xfc) { r=PON_REASON_BUSY;goto failed; }
    if ((r=read_byte(io,CTL,&s->original_ctl))) goto failed;
    if (s->enable_offset==CTL) s->original_enable=s->original_ctl;
    else if ((r=read_byte(io,CTL2,&s->original_enable))) goto failed;
    unsigned next_reason=(s->original_reason&3)|4;
    unsigned next_ctl=(s->original_ctl&~15u)|1;
    if (s->enable_offset==CTL) next_ctl&=~EN;
    if ((r=checked_write(io,s,REASON,next_reason))) goto failed;
    if ((r=checked_write(io,s,s->enable_offset,s->original_enable&~EN))) goto failed;
    if ((r=io->delay_us(io->ctx,500))) goto failed;
    if ((r=checked_write(io,s,CTL,next_ctl))) goto failed;
    unsigned next_enable=(s->enable_offset==CTL ? next_ctl : s->original_enable)|EN;
    if ((r=checked_write(io,s,s->enable_offset,next_enable))) goto failed;
    unsigned value;
    if ((r=read_byte(io,REASON,&value))) goto failed;
    if (value!=next_reason) { r=PON_READBACK;goto failed; }
    if ((r=read_byte(io,CTL,&value))) goto failed;
    if (value!=(s->enable_offset==CTL ? next_enable : next_ctl)) { r=PON_READBACK;goto failed; }
    if ((r=read_byte(io,s->enable_offset,&value))) goto failed;
    if (value!=next_enable) { r=PON_READBACK;goto failed; }
    s->completed=1;s->cause=PON_OK;
    return PON_OK;
failed:
    s->cause=r;
    return r;
}
/* Gen2 secondary reset policy from qpnp_pon_reset_config(WARM_RESET).
 * Unlike primary Recovery preparation, no reboot reason belongs to this PMIC. */
int PbamPrepareSecondaryWarmReset(const WarmIo *io,WarmResult *s) {
    if (!s) return PON_BAD_ARG;
    *s=(WarmResult){0};
    int r=PON_BAD_ARG;
    if (!io || !io->read8 || !io->write8 || !io->delay_us) goto failed;
    if ((r=read_byte(io,SUBTYPE,&s->subtype))) goto failed;
    if (s->subtype!=4 && s->subtype!=5) { r=PON_UNSUPPORTED;goto failed; }
    if ((r=read_byte(io,REV,&s->revision))) goto failed;
    s->enable_offset=CTL2;
    if ((r=read_byte(io,CTL,&s->original_ctl))) goto failed;
    if ((r=read_byte(io,CTL2,&s->original_enable))) goto failed;
    unsigned next_ctl=(s->original_ctl&~15u)|1;
    unsigned next_enable=s->original_enable|EN;
    if ((r=checked_write(io,s,CTL2,s->original_enable&~EN))) goto failed;
    if ((r=io->delay_us(io->ctx,500))) goto failed;
    if ((r=checked_write(io,s,CTL,next_ctl))) goto failed;
    if ((r=checked_write(io,s,CTL2,next_enable))) goto failed;
    unsigned value;
    if ((r=read_byte(io,CTL,&value))) goto failed;
    if (value!=next_ctl) { r=PON_READBACK;goto failed; }
    if ((r=read_byte(io,CTL2,&value))) goto failed;
    if (value!=next_enable) { r=PON_READBACK;goto failed; }
    s->completed=1;s->cause=PON_OK;
    return PON_OK;
failed:
    s->cause=r;
    return r;
}
#endif
