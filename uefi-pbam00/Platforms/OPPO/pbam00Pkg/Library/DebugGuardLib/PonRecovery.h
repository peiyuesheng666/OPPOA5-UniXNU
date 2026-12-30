#pragma once
#include <stdint.h>

/* Small, bounded SPMI-v2 access layer. IO callbacks are injectable for host tests. */
enum { PON_OK=0, PON_BAD_ARG=-1, PON_NO_CHANNEL=-2, PON_TIMEOUT=-3,
       PON_ARB_ERROR=-4, PON_READBACK=-5, PON_UNSUPPORTED=-6, PON_REASON_BUSY=-7, PON_NOT_OWNER=-8 };
typedef struct {
  void *ctx;
  uint32_t (*read32)(void *, uint32_t);
  void (*write32)(void *, uint32_t, uint32_t);
  void (*barrier)(void *);
} PonIo;
int PonFindChannel(const PonIo *, unsigned sid, unsigned pid, unsigned *channel);
int PonReadByte(const PonIo *, unsigned channel, unsigned sid, unsigned pid, unsigned offset, unsigned *value);
int PonWriteByte(const PonIo *, unsigned channel, unsigned sid, unsigned pid, unsigned offset, unsigned value);
int PonSetRecoveryReason(const PonIo *, unsigned channel);
/* Read-only version/map/EE-owner check; does not issue an SPMI command. */
int PonCheckWriteAccess(const PonIo *,unsigned channel,unsigned sid,unsigned pid);
