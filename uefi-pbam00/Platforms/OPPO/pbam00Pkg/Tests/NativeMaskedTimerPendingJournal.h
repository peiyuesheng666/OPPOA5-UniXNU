#pragma once
/* Explicit native DEBUG diagnostic; no new memory extent or journal version.
 * Exactly47 existing records + three replacements =50 records in the same
 * first4096B. No BOARD_LOG changes. Old occupied/torn/corrupt data fail closed.
 */
#include "../Sec/DebugPstoreJournal.h"
#define PBAM_MASKEDPENDING_INITIAL 0x41354db0u
#define PBAM_MASKEDPENDING_ASSERT 0x41354db1u
#define PBAM_MASKEDPENDING_RESTORED 0x41354db2u
#define PBAM_MASKEDPENDING_FAIL 0x41354dbfu
static int native_maskedpending_nibble(unsigned c) {
    if(c>='0' && c<='9')return (int)(c-'0');
    if(c>='a' && c<='f')return (int)(c-'a'+10);
    return -1;
}
static int native_maskedpending_ready(const volatile unsigned *slot,unsigned capacity,unsigned nonce) {
    static const char marker[]="PBAM00-UEFI-V2 ";
    if(PBAM_JOURNAL_LINES!=50u || !slot || ((unsigned long)slot&3) ||
       capacity!=4096u || capacity<12+PBAM_JOURNAL_BYTES || !nonce ||
       slot[0]!=0x43474244 || slot[1]!=PBAM_JOURNAL_BYTES || slot[2]!=PBAM_JOURNAL_BYTES)return 0;
    const volatile unsigned char *p=(const volatile unsigned char *)(slot+3);
    if(!journal_equal(p,journal_envelope,sizeof(journal_envelope)-1))return 0;
    p+=sizeof(journal_envelope)-1;
    for(unsigned row=0;row<50u;row++,p+=80u) {
        if(row>=47u) {if(!journal_empty_line(p))return 0;continue;}
        if(!journal_equal(p,marker,sizeof(marker)-1) || p[79]!='\n')return 0;
        unsigned w[8]={0};
        for(unsigned i=0;i<32u;i++) {
            int hi=native_maskedpending_nibble(p[sizeof(marker)-1+2*i]),lo=native_maskedpending_nibble(p[sizeof(marker)+2*i]);
            if(hi<0 || lo<0)return 0;
            w[i/4]|=(unsigned)((hi<<4)|lo)<<(8*(i%4));
        }
        if(w[6]!=nonce || w[7]!=~nonce)return 0;
        /* Last old record MUST be phase9 DXE-entry with original timing tag.
         * Do not treat an arbitrary47-line record as this transaction prefix. */
        if(row==46u && (w[0]!=9u || w[4]!=0x4135544du || w[5]!=0x41354631u || !w[3]))return 0;
    }
    return 1;
}
static inline int native_maskedpending_emit(volatile unsigned *slot,unsigned capacity,const unsigned data[5],unsigned tag,unsigned nonce) {
    if(!data || !nonce || (tag!=PBAM_MASKEDPENDING_INITIAL && tag!=PBAM_MASKEDPENDING_ASSERT && tag!=PBAM_MASKEDPENDING_RESTORED && tag!=PBAM_MASKEDPENDING_FAIL))return 0;
    unsigned record[8];for(unsigned i=0;i<5u;i++)record[i]=data[i];
    record[5]=tag;record[6]=nonce;record[7]=~nonce;
    return journal_append(slot,capacity,(const volatile unsigned char *)record);
}
