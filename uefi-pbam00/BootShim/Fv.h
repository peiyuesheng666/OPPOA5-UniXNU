#pragma once
// Little-endian, single FV with a forward AArch64 reset branch. Structural
// checks only: the header checksum is not authentication of the FD contents.
static unsigned fv16(const unsigned char *p) {
    return p[0] | ((unsigned)p[1]<<8);
}
static unsigned fv32(const unsigned char *p) {
    return fv16(p) | (fv16(p+2)<<16);
}
static int fv_valid(const unsigned char *p, unsigned long long size) {
    if (size<72 || size>0xffffffffULL || fv32(p+32)!=size || fv32(p+36) ||
        fv32(p+40)!=0x4856465f || p[55]!=2) return 0;
    unsigned len=fv16(p+48), op=fv32(p), offset=(op&0x3ffffffU)<<2;
    if (len<72 || len>size || (len&1) || (op>>25)!=10 ||
        offset<len || offset>size-4) return 0;
    unsigned sum=0;
    for (unsigned i=0;i<len;i+=2) sum+=fv16(p+i);
    return !(sum&0xffff);
}
