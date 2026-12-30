/* Minimal freestanding primitives for the read-only libfdt subset. */
#include <stddef.h>
#include <stdint.h>
/* GCC may_alias permits ordinary object representations, as with byte copies.
 * Wide accesses are used only inside n and when BOTH addresses are aligned. */
typedef uint64_t PbamCopyWord __attribute__((__may_alias__));
#include <string.h>
size_t strlen(const char *s) { size_t i=0; while(s[i]) ++i; return i; }
size_t strnlen(const char *s,size_t n) { size_t i=0; while(i<n && s[i]) ++i; return i; }
int memcmp(const void *a,const void *b,size_t n) {
    const unsigned char *x=a,*y=b;
    /* Equality skips whole aligned words; the first unequal word is still
     * compared bytewise for unsigned-byte lexicographic/endian-independent sign.
     * No speculative next-word read or access past n is permitted. */
    if ((((uintptr_t)x^(uintptr_t)y)&7u)==0) {
        while(n && ((uintptr_t)x&7u)) {
            if(*x!=*y) return (int)*x-(int)*y;
            ++x;++y;--n;
        }
        while(n>=sizeof(PbamCopyWord)) {
            if(*(const PbamCopyWord *)x!=*(const PbamCopyWord *)y) break;
            x+=sizeof(PbamCopyWord);y+=sizeof(PbamCopyWord);n-=sizeof(PbamCopyWord);
        }
    }
    for(size_t i=0;i<n;i++) if(x[i]!=y[i]) return (int)x[i]-(int)y[i];
    return 0;
}
void *memchr(const void *p,int c,size_t n) {
    const unsigned char *s=p;
    for(size_t i=0;i<n;i++) if(s[i]==(unsigned char)c) return (void *)(s+i);
    return NULL;
}
void *memcpy(void *d,const void *s,size_t n) {
    unsigned char *dst=d;const unsigned char *src=s;
    /* memcpy's regions must not overlap. Different alignment residues retain
     * the byte fallback; never issue an unaligned MMU-off native word access. */
    if ((((uintptr_t)dst^(uintptr_t)src)&7u)==0) {
        while(n && ((uintptr_t)dst&7u)) {*dst++=*src++;--n;}
        while(n>=sizeof(PbamCopyWord)) {
            *(PbamCopyWord *)dst=*(const PbamCopyWord *)src;
            dst+=sizeof(PbamCopyWord);src+=sizeof(PbamCopyWord);n-=sizeof(PbamCopyWord);
        }
    }
    for(size_t i=0;i<n;i++) dst[i]=src[i];
    return d;
}
char *strrchr(const char *s,int c) {
    char *r=NULL;
    do { if(*s==(char)c) r=(char *)s; } while(*s++);
    return r;
}

/* Compiler-emitted structure initialization also needs this in the raw Shim. */
void *memset(void *dst,int value,size_t n) {
    unsigned char *bytes=dst;
    for(size_t i=0;i<n;i++) bytes[i]=(unsigned char)value;
    return dst;
}
