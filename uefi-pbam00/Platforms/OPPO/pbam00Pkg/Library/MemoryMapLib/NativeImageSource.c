#include "NativeImageSource.h"
/* Pinned to out/stock/original-boot.img, SHA256
 * 7500590f7da8228624df54683a323f46d434cb60a3f4a1d974afd22c21cb9398.
 * Exact 64-byte little-endian ARM64 header; not an authenticator. */
static const unsigned header_words[16]={
    0x91005a4d,0x145dffff,0x80000,0,0x1ebb000,0,0xa,0,
    0,0,0,0,0,0,0x644d5241,0x40
};
static int bounds(Phys start,Phys top,Span *image) {
    if (start<PBAM_IMAGE_SHIM_RVA || start>=top || top>0xffffffffULL ||
        ((start|top)&4095)) return 0;
    Phys base=start-PBAM_IMAGE_SHIM_RVA;
    if (base<0x10000000ULL || base>0xffc00000ULL-PBAM_IMAGE_DECLARED_BYTES ||
        top>base+PBAM_IMAGE_DECLARED_BYTES) return 0;
    *image=(Span){base,base+PBAM_IMAGE_DECLARED_BYTES};
    return 1;
}
enum PbamNativeImageResult PbamPlanNativeImageSource(const void *dt,unsigned length,
    Phys fdt_phys,Phys start,Phys top,const Span *other_live,unsigned count,
    PbamNativeImagePlan *out) {
    if (!out) return PBAM_IMAGE_ARGUMENT;
    *out=(PbamNativeImagePlan){0};
    if (!dt || length<40 || length>0x200000 || !fdt_phys || (fdt_phys&7) ||
        fdt_phys>=0x100000000ULL || length>0x100000000ULL-fdt_phys ||
        !other_live || !count || count>64) return PBAM_IMAGE_ARGUMENT;
    Span image,live[66];
    if (!bounds(start,top,&image)) return PBAM_IMAGE_RANGE;
    for (unsigned i=0;i<count;i++) {
        if (!other_live[i].base || other_live[i].base>=other_live[i].end ||
            other_live[i].end>0x100000000ULL) return PBAM_IMAGE_ARGUMENT;
        live[i]=other_live[i];
    }
    /* Conservative known LK ELF+heap and scratch, NOT a complete DMA ledger. */
    live[count]=(Span){0x8f600000ULL,0x90000000ULL};
    live[count+1]=(Span){0xa0100000ULL,0xbff00000ULL};
    enum PbamResult gate=PbamCheckHandoff(dt,length,fdt_phys,live,count+2,
                                       image.base,image.end-image.base);
    out->handoff_checked=1;out->handoff_result=gate;
    if (gate!=PBAM_OK) return PBAM_IMAGE_HANDOFF;
    out->image=image;out->shim=(Span){start,top};
    return PBAM_IMAGE_OK;
}
int PbamNativeImageReadAddress(const PbamNativeImagePlan *plan,Phys address) {
    Span expected;
    if (!plan || plan->handoff_checked!=1 || plan->handoff_result!=PBAM_OK ||
        !bounds(plan->shim.base,plan->shim.end,&expected) ||
        plan->image.base!=expected.base || plan->image.end!=expected.end || (address&3)) return 0;
    return (address>=expected.base && address<expected.base+64) ||
           address==expected.base+PBAM_IMAGE_STARTUP_RVA;
}
enum PbamNativeImageResult PbamObserveNativeImageSource(const void *dt,unsigned length,
    Phys fdt_phys,Phys start,Phys top,const Span *other_live,unsigned count,
    PbamImageReadWord read_word,void *context,PbamNativeImageObservation *out) {
    if (!out) return PBAM_IMAGE_ARGUMENT;
    *out=(PbamNativeImageObservation){0};
    if (!read_word) return PBAM_IMAGE_ARGUMENT;
    enum PbamNativeImageResult status=PbamPlanNativeImageSource(dt,length,fdt_phys,
                                            start,top,other_live,count,&out->plan);
    if (status!=PBAM_IMAGE_OK) return status;
    for (unsigned i=0;i<16;i++) {
        Phys address=out->plan.image.base+4*i;
        unsigned value=0;
        if (!PbamNativeImageReadAddress(&out->plan,address) ||
            read_word(context,address,&value)!=1) return PBAM_IMAGE_READ;
        out->header[i]=value;out->words_read++;
    }
    for (unsigned i=0;i<16;i++)
        if (out->header[i]!=header_words[i]) return PBAM_IMAGE_HEADER;
    out->header_matched=1;
    unsigned value=0;
    Phys address=out->plan.image.base+PBAM_IMAGE_STARTUP_RVA;
    if (!PbamNativeImageReadAddress(&out->plan,address) ||
        read_word(context,address,&value)!=1) return PBAM_IMAGE_READ;
    out->startup_instruction=value;out->words_read++;
    if (value!=PBAM_IMAGE_STARTUP_B) return PBAM_IMAGE_STARTUP;
    out->startup_matched=1;
    return PBAM_IMAGE_OK;
}

int PbamNativeImageObservationValid(const PbamNativeImageObservation *o) {
    if (!o || o->words_read!=17 || o->header_matched!=1 || o->startup_matched!=1 ||
        o->startup_instruction!=PBAM_IMAGE_STARTUP_B ||
        !PbamNativeImageReadAddress(&o->plan,o->plan.image.base)) return 0;
    for (unsigned i=0;i<16;i++) if (o->header[i]!=header_words[i]) return 0;
    return 1;
}
