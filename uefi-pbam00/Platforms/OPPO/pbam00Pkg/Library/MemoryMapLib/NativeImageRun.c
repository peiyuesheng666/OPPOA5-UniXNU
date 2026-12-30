#include "NativeImageRun.h"
#include "../../Sec/BoardLayout.h"
#include "../../Sec/DebugJournalDescriptor.h"
int PbamBindNativeImageRun(const volatile unsigned *log,Phys dt,unsigned bytes,
 Phys slot,unsigned stage,const PbamImageBuild *expected,PbamImageBinding *out) {
 if(!out)return 0;
 *out=(PbamImageBinding){0};
 if(!log || !expected || !expected->nonce || dt>0xffffffffULL || slot>0xffffffffULL ||
    (stage!=0x41354732u && stage!=0x41354631u))return 0;
 unsigned prefix[22];
 for(unsigned i=0;i<22;i++)prefix[i]=log[i];
 for(unsigned i=0;i<22;i++)if(prefix[i]!=log[i])return 0;
 unsigned long long selected=0;
 if(!journal_descriptor(prefix,SEC_FV_BASE,SEC_TOP,&selected) || selected!=slot ||
    prefix[5]!=stage || prefix[6]!=expected->nonce || prefix[7]!=~expected->nonce ||
    prefix[18]!=(unsigned)dt || prefix[19]!=bytes ||
    !expected->shim_bytes || (expected->shim_bytes&4095) ||
    expected->shim_bytes>PBAM_IMAGE_DECLARED_BYTES-PBAM_IMAGE_SHIM_RVA)return 0;
 PbamImageBinding binding={expected->nonce,(unsigned)dt,bytes,(unsigned)slot,{0},expected->shim_bytes};
 for(unsigned i=0;i<4;i++){
  if(!expected->build[i])return 0;
  binding.build[i]=expected->build[i];
 }
 *out=binding;return 1;
}
