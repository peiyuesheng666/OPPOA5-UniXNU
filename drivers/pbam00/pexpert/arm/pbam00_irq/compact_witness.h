/* PBAM00 DEBUG v170: pure, bounded formatter; caller owns exactly 79 bytes.
 * Row newline byte 79 is never touched. No pointers/register access/backend. */
#ifndef PBAM_COMPACT_WITNESS_H
#define PBAM_COMPACT_WITNESS_H
static void PbamCompactHex(volatile char *o, uint64_t value, unsigned digits) {
 static const char hx[]="0123456789abcdef";
 for(unsigned i=0;i<digits;i++) o[i]=hx[(value>>((digits-1-i)*4))&15];
}
static void PbamCompactInit(volatile char *o, const char *t, unsigned len) {
 for(unsigned i=0;i<79;i++) o[i]=i<len?t[i]:' ';
}
static const char PbamCompactIqTemplate[]="IQ:E000000 X000000 P00 T0000000000000000 V00000000 C0 I000 L0000000000000000";
static const char PbamCompactTpTemplate[]="TP:N000000 T0000000000000000 D00000000 V00000000 C0 A00000000 R0000000000000000";
_Static_assert(sizeof(PbamCompactIqTemplate)-1<=79,"IRQ row exceeds capacity");
_Static_assert(sizeof(PbamCompactTpTemplate)-1<=79,"timer row exceeds capacity");
static void PbamCompactIrqPhase(volatile char *o, uint32_t phase) {
 PbamCompactHex(o+20,phase,2);
}
static void PbamCompactIrqSnapshot(volatile char *o, uint32_t entries,
 uint32_t exits,uint64_t ticks,uint32_t tval,uint32_t ctl,uint32_t id,uint64_t pc) {
 PbamCompactHex(o+4,entries,6);
 PbamCompactHex(o+12,exits,6);
 PbamCompactHex(o+24,ticks,16);
 PbamCompactHex(o+42,tval,8);
 PbamCompactHex(o+52,ctl,1);
 PbamCompactHex(o+55,id,3);
 PbamCompactHex(o+60,pc,16);
}
static void PbamCompactTimerSnapshot(volatile char *o, uint32_t seq,uint64_t ticks,
 uint32_t dec,uint32_t tval,uint32_t ctl,uint32_t daif,uint64_t rtc_pop) {
 PbamCompactHex(o+12,ticks,16);
 PbamCompactHex(o+30,dec,8);
 PbamCompactHex(o+40,tval,8);
 PbamCompactHex(o+50,ctl,1);
 PbamCompactHex(o+53,daif,8);
 PbamCompactHex(o+63,rtc_pop,16);
 PbamCompactHex(o+4,seq,6);
}
#endif
