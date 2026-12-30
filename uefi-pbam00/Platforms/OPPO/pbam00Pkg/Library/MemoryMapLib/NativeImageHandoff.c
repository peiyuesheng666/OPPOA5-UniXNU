#include "NativeImageHandoff.h"
static int binding_ok(const PbamImageBinding *b) {
 if(!b || !b->nonce || !b->dt || (b->dt&7) || b->dt_bytes<40 ||
    b->dt_bytes>0x200000 || (Phys)b->dt+b->dt_bytes>0x100000000ULL ||
    !b->shim_bytes || (b->shim_bytes&4095) || b->shim_bytes>PBAM_IMAGE_DECLARED_BYTES-PBAM_IMAGE_SHIM_RVA ||
    !b->slot || (b->slot&4095) || (Phys)b->slot+4096>0x100000000ULL)return 0;
 for(unsigned i=0;i<4;i++)if(!b->build[i])return 0;
 return (Phys)b->dt+b->dt_bytes<=b->slot || (Phys)b->slot+4096<=b->dt;
}
static int disjoint(Span s,Phys base,Phys n) {return s.end<=base || base+n<=s.base;}
int PbamBuildImageHandoff(const PbamNativeImageObservation *o,
 const PbamImageBinding *b,unsigned out[PBAM_IMAGE_HANDOFF_WORDS]) {
 if(!out)return 0;
 for(unsigned i=0;i<PBAM_IMAGE_HANDOFF_WORDS;i++)out[i]=0;
 if(!binding_ok(b) || !PbamNativeImageObservationValid(o) ||
    o->plan.shim.end-o->plan.shim.base!=b->shim_bytes ||
    !disjoint(o->plan.image,b->dt,b->dt_bytes) || !disjoint(o->plan.image,b->slot,4096))return 0;
 out[0]=PBAM_IMAGE_HANDOFF_MAGIC;out[1]=~out[0];
 out[2]=PBAM_IMAGE_HANDOFF_VERSION;out[3]=PBAM_IMAGE_HANDOFF_WORDS;
 out[4]=b->nonce;out[5]=~b->nonce;out[6]=b->dt;out[7]=b->dt_bytes;
 out[8]=~b->dt;out[9]=~b->dt_bytes;
 for(unsigned i=0;i<4;i++)out[10+i]=b->build[i];
 out[14]=(unsigned)o->plan.image.base;out[15]=(unsigned)o->plan.image.end;
 out[16]=(unsigned)o->plan.shim.base;out[17]=(unsigned)o->plan.shim.end;
 out[18]=b->slot;out[19]=~b->slot;out[20]=(unsigned)PBAM_IMAGE_DECLARED_BYTES;
 out[21]=o->words_read;out[22]=o->header_matched;out[23]=o->startup_matched;
 for(unsigned i=0;i<16;i++)out[24+i]=o->header[i];
 out[40]=o->startup_instruction;out[41]=o->plan.handoff_checked;
 out[42]=(unsigned)o->plan.handoff_result;
 out[43]=b->shim_bytes;
 /* 44..47 remain zero, exact version1 encoding. */
 return 1;
}
int PbamPublishImageHandoff(const PbamNativeImageObservation *o,const PbamImageBinding *b,
 PbamImageLogWrite write_word,PbamImageLogBarrier barrier,void *context) {
 unsigned words[PBAM_IMAGE_HANDOFF_WORDS];
 if(!write_word || !barrier || !PbamBuildImageHandoff(o,b,words))return 0;
 if(write_word(context,PBAM_IMAGE_HANDOFF_WORD,0)!=1)return 0;
 /* First barrier prevents prior commit surviving while body is overwritten.
  * It does not recover any callback failure or a concurrent writer. */
 if(barrier(context)!=1)return 0;
 for(unsigned i=1;i<PBAM_IMAGE_HANDOFF_WORDS;i++)
  if(write_word(context,PBAM_IMAGE_HANDOFF_WORD+i,words[i])!=1)return 0;
 if(barrier(context)!=1 || write_word(context,PBAM_IMAGE_HANDOFF_WORD,words[0])!=1 ||
    barrier(context)!=1)return 0;
 return 1;
}
int PbamReadImageHandoff(const PbamImageBinding *expected,PbamImageLogRead read_word,
 void *context,PbamNativeImageObservation *out) {
 if(!out)return 0;
 *out=(PbamNativeImageObservation){0};
 if(!binding_ok(expected) || !read_word)return 0;
 unsigned words[PBAM_IMAGE_HANDOFF_WORDS];
 for(unsigned i=0;i<PBAM_IMAGE_HANDOFF_WORDS;i++)
  if(read_word(context,PBAM_IMAGE_HANDOFF_WORD+i,&words[i])!=1)return 0;
 if(words[0]!=PBAM_IMAGE_HANDOFF_MAGIC)return 0;
 for(unsigned i=0;i<PBAM_IMAGE_HANDOFF_WORDS;i++) {
  unsigned v=0;
  if(read_word(context,PBAM_IMAGE_HANDOFF_WORD+i,&v)!=1 || v!=words[i])return 0;
 }
 PbamNativeImageObservation o={0};
 o.plan.image=(Span){words[14],words[15]};o.plan.shim=(Span){words[16],words[17]};
 o.words_read=words[21];o.header_matched=words[22];o.startup_matched=words[23];
 for(unsigned i=0;i<16;i++)o.header[i]=words[24+i];
 o.startup_instruction=words[40];o.plan.handoff_checked=words[41];
 /* Validate the numeric enum before conversion. Version1 has only PBAM_OK. */
 if(words[42]!=(unsigned)PBAM_OK)return 0;
 o.plan.handoff_result=PBAM_OK;
 unsigned canonical[PBAM_IMAGE_HANDOFF_WORDS];
 if(!PbamBuildImageHandoff(&o,expected,canonical))return 0;
 for(unsigned i=0;i<PBAM_IMAGE_HANDOFF_WORDS;i++)if(words[i]!=canonical[i])return 0;
 *out=o;return 1;
}
