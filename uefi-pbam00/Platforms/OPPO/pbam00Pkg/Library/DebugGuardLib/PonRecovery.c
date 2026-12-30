#ifdef PBAM_DEBUG_GUARD
#include "PonRecovery.h"

#define ARB_CORE 0x0200f000u
#define MAP_BASE (ARB_CORE+0x800u)
#define SPMI_BASE 0x02000000u
#define V2_BASE (SPMI_BASE+0x00400000u)
#define OWNER_BASE 0x0200a700u
#define STRIDE 0x8000u
#define STATUS 0x08u
#define WDATA 0x10u
#define RDATA 0x18u
#define CMD 0x00u
#define HW_VERSION (SPMI_BASE+0xf000u)
#define V2_MIN 0x20010000u
#define SID_PON 0u
#define PID_PON 8u
#define PON_SOFT_RB_SPARE 0x8fu
#define RECOVERY_REASON 1u
#define REASON_MASK 0xfcu
#define SPMI_READ_LONG 1u
#define SPMI_WRITE_LONG 0u
#define POLL_LIMIT 100000u

static int valid(const PonIo *io) { return io && io->read32 && io->write32 && io->barrier; }
static int transact(const PonIo *io, unsigned ch, unsigned sid, unsigned pid, unsigned off, int write, unsigned *data) {
  if (!valid(io)||ch>=256||sid>15||pid>255||off>255||!data) return PON_BAD_ARG;
  unsigned st=io->read32(io->ctx,HW_VERSION);
  if(st<V2_MIN || st>=0x30000000u) return PON_UNSUPPORTED;
  unsigned map=io->read32(io->ctx,MAP_BASE+4*ch);
  if (!map || ((map>>8)&4095u)!=((sid<<8)|pid))
    return PON_NO_CHANNEL;
  /* V2 ownership is cnfg + 0x700 + 4*APID, bits [2:0]. */
  if (write && (io->read32(io->ctx,OWNER_BASE+4*ch)&7u)!=0u) return PON_NOT_OWNER;
  uint32_t base=(write ? V2_BASE : 0x02c00000u)+ch*STRIDE;
  io->write32(io->ctx,base+4,0);
  if(write) io->write32(io->ctx,base+WDATA,*data&255u);
  io->barrier(io->ctx);
  /* V2 embeds SID/PID in channel-map routing; command carries offset and byte-count. */
  uint32_t cmd=((write?SPMI_WRITE_LONG:SPMI_READ_LONG)<<27)|
      (off<<4);
  io->write32(io->ctx,base+CMD,cmd); io->barrier(io->ctx);
  for(unsigned i=0;i<POLL_LIMIT;i++){
    st=io->read32(io->ctx,base+STATUS);
    if(st==0) continue;
    if(st==1){ if(!write){*data=io->read32(io->ctx,base+RDATA)&255u;} return PON_OK; }
    return PON_ARB_ERROR;
  }
  return PON_TIMEOUT;
}
int PonFindChannel(const PonIo *io,unsigned sid,unsigned pid,unsigned *channel){
  if(!valid(io)||!channel||sid>15||pid>255)return PON_BAD_ARG;
  unsigned version=io->read32(io->ctx,HW_VERSION);
  if(version<V2_MIN || version>=0x30000000u)return PON_UNSUPPORTED;
  for(unsigned i=0;i<256;i++){uint32_t m=io->read32(io->ctx,MAP_BASE+4*i);if(m&&((m>>16)&15u)==sid&&((m>>8)&255u)==pid){*channel=i;return PON_OK;}}
  return PON_NO_CHANNEL;
}
int PonReadByte(const PonIo *io,unsigned ch,unsigned sid,unsigned pid,unsigned off,unsigned *value){return transact(io,ch,sid,pid,off,0,value);}
int PonWriteByte(const PonIo *io,unsigned ch,unsigned sid,unsigned pid,unsigned off,unsigned value){if(value>255)return PON_BAD_ARG; return transact(io,ch,sid,pid,off,1,&value);}
int PonCheckWriteAccess(const PonIo *io,unsigned ch,unsigned sid,unsigned pid){
  if(!valid(io)||ch>=256||sid>15||pid>255)return PON_BAD_ARG;
  unsigned version=io->read32(io->ctx,HW_VERSION);
  if(version<V2_MIN||version>=0x30000000u)return PON_UNSUPPORTED;
  unsigned map=io->read32(io->ctx,MAP_BASE+4*ch);
  if(!map||((map>>8)&4095u)!=((sid<<8)|pid))return PON_NO_CHANNEL;
  return (io->read32(io->ctx,OWNER_BASE+4*ch)&7u)==0u?PON_OK:PON_NOT_OWNER;
}
int PonSetRecoveryReason(const PonIo *io,unsigned channel){
  unsigned old=0,verify=0; int r=PonReadByte(io,channel,SID_PON,PID_PON,PON_SOFT_RB_SPARE,&old);if(r)return r;
  /* A pending reason (including stale Recovery) belongs to the previous
   * boot. Never overwrite it or claim a fresh one-shot arm. */
  if(old & REASON_MASK) return PON_REASON_BUSY;
  unsigned next=(old&~REASON_MASK)|((RECOVERY_REASON<<2)&REASON_MASK);
  if((r=PonWriteByte(io,channel,SID_PON,PID_PON,PON_SOFT_RB_SPARE,next)))return r;
  if((r=PonReadByte(io,channel,SID_PON,PID_PON,PON_SOFT_RB_SPARE,&verify)))return r;
  return verify==next?PON_OK:PON_READBACK;
}

#endif
