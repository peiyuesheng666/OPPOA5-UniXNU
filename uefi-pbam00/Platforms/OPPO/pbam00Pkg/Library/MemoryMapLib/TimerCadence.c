/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "TimerCadence.h"
static void copy(PbamTimerCadence *o,const PbamTimerCadence *v){
 o->hz=v->hz;o->period_100ns=v->period_100ns;o->ticks=v->ticks;
 o->deadline=v->deadline;o->last_count=v->last_count;o->deliveries=v->deliveries;
}
static int valid(const PbamTimerCadence *v){
 if(!v || v->hz!=PBAM_TIMER_HZ || !v->period_100ns ||
    v->period_100ns>PBAM_TIMER_MAX_PERIOD || v->period_100ns%PBAM_TIMER_PERIOD_QUANTUM)return 0;
 return v->ticks==v->period_100ns/PBAM_TIMER_PERIOD_QUANTUM*PBAM_TIMER_TICK_QUANTUM &&
   v->last_count<v->deadline && v->deadline-v->last_count<=v->ticks;
}
int PbamTimerPrepare(uint64_t hz,uint64_t requested,uint64_t now,PbamTimerCadence *out){
 if(!out || hz!=PBAM_TIMER_HZ || !requested || requested>PBAM_TIMER_MAX_PERIOD)return CADENCE_ARGUMENT;
 uint64_t units=(requested+PBAM_TIMER_PERIOD_QUANTUM-1)/PBAM_TIMER_PERIOD_QUANTUM;
 PbamTimerCadence v;
 v.hz=hz;v.period_100ns=units*PBAM_TIMER_PERIOD_QUANTUM;v.ticks=units*PBAM_TIMER_TICK_QUANTUM;
 if(now>PBAM_TIMER_U64_MAX-v.ticks)return CADENCE_OVERFLOW;
 v.deadline=now+v.ticks;v.last_count=now;v.deliveries=0;copy(out,&v);return CADENCE_OK;
}
int PbamTimerNext(const PbamTimerCadence *live,uint64_t now,PbamTimerCadence *out,uint64_t *elapsed,uint64_t *periods){
 if(!live || !out || !elapsed || !periods || elapsed==periods)return CADENCE_ARGUMENT;
 if(!valid(live))return CADENCE_STATE;
 if(now<live->deadline || now<live->last_count)return CADENCE_TIME;
 uint64_t skipped=(now-live->deadline)/live->ticks;
 if(skipped==PBAM_TIMER_U64_MAX || live->deliveries==PBAM_TIMER_U64_MAX)return CADENCE_OVERFLOW;
 uint64_t n=skipped+1;
 if(n>(PBAM_TIMER_U64_MAX-live->deadline)/live->ticks || n>PBAM_TIMER_U64_MAX/live->period_100ns)return CADENCE_OVERFLOW;
 PbamTimerCadence v;
 v.hz=live->hz;v.period_100ns=live->period_100ns;v.ticks=live->ticks;
 v.deadline=live->deadline+n*live->ticks;v.last_count=now;v.deliveries=live->deliveries+1;
 uint64_t delta=n*v.period_100ns;
 copy(out,&v);*elapsed=delta;*periods=n;return CADENCE_OK;
}
