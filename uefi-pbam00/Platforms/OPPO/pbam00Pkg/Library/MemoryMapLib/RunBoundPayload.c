#include "RunBoundPayload.h"
#include <Library/BaseMemoryLib.h>
#include <libfdt.h>

STATIC int LogRead(void *Context,unsigned Word,unsigned *Value) {
  CONST volatile unsigned *log=Context;
  if(!Value || Word<PBAM_IMAGE_HANDOFF_WORD ||
     Word>=PBAM_IMAGE_HANDOFF_WORD+PBAM_IMAGE_HANDOFF_WORDS)return 0;
  *Value=log[Word];return 1;
}
STATIC BOOLEAN Property(VOID *Dt,int Chosen,CONST CHAR8 *Name,
                        VOID **Pointer,unsigned *Width,UINT64 *Value) {
  int length;
  CONST VOID *p=fdt_getprop(Dt,Chosen,Name,&length);
  if(!p || (length!=4 && length!=8))return FALSE;
  *Pointer=(VOID *)p;*Width=(unsigned)length;
  *Value=length==4?fdt32_ld(p):fdt64_ld(p);return TRUE;
}
STATIC VOID Store(VOID *Pointer,unsigned Width,UINT64 Value) {
  if(Width==4){fdt32_t encoded=cpu_to_fdt32((UINT32)Value);CopyMem(Pointer,&encoded,4);}
  else {fdt64_t encoded=cpu_to_fdt64(Value);CopyMem(Pointer,&encoded,8);}
}
EFI_STATUS PbamPublishRunBoundPayload(VOID *Dt,UINTN Bytes,UINT64 FdtPhys,
    UINT64 Original,UINT64 Slot,CONST volatile unsigned *Log,
    CONST PbamImageBuild *Expected,CONST Span *Live,unsigned Count,Span Arena,
    PbamImagePayloadPlan *Out) {
  if(!Out)return EFI_INVALID_PARAMETER;
  ZeroMem(Out,sizeof *Out);
  if(!Dt || Bytes<sizeof(struct fdt_header) || Bytes>SIZE_2MB ||
     !Live || !Count || Count>58 || !Log || !Expected ||
     !Original || Original+Bytes<=Original || Original+Bytes>0x100000000ULL ||
     fdt_check_full(Dt,Bytes) || fdt_totalsize(Dt)!=Bytes)
    return EFI_INVALID_PARAMETER;
  PbamImageBinding binding;
  if(!PbamBindNativeImageRun(Log,Original,(unsigned)Bytes,Slot,0x41354631u,Expected,&binding))
    return EFI_ACCESS_DENIED;
  PbamNativeImageObservation observed;
  if(!PbamReadImageHandoff(&binding,LogRead,(VOID *)Log,&observed))return EFI_COMPROMISED_DATA;
  int chosen=fdt_path_offset(Dt,"/chosen");
  VOID *start_ptr=NULL,*end_ptr=NULL;unsigned start_width=0,end_width=0;
  UINT64 old_start=0,old_end=0;
  if(chosen<0 || !Property(Dt,chosen,"linux,initrd-start",&start_ptr,&start_width,&old_start) ||
     !Property(Dt,chosen,"linux,initrd-end",&end_ptr,&end_width,&old_end) ||
     !old_start || old_end<=old_start || old_end>0x100000000ULL)
    return EFI_INVALID_PARAMETER;
  Span live[61];
  for(unsigned i=0;i<Count;i++)live[i]=Live[i];
  live[Count]=(Span){old_start,old_end};
  live[Count+1]=(Span){Original,Original+Bytes};
  live[Count+2]=(Span){Slot,Slot+EFI_PAGE_SIZE};
  /* Re-evaluate current copied FDT and full live inventory before editing
   * initrd. The copied observer record alone does not attest current layout.
   */
  PbamNativeImagePlan current;
  if(PbamPlanNativeImageSource(Dt,(unsigned)Bytes,FdtPhys,observed.plan.shim.base,
       observed.plan.shim.end,live,Count+3,&current)!=PBAM_IMAGE_OK ||
     current.image.base!=observed.plan.image.base || current.image.end!=observed.plan.image.end)
    return EFI_ACCESS_DENIED;
  UINT64 start=current.image.base+PBAM_IMAGE_PAYLOAD_RVA,end=start+PBAM_IMAGE_PAYLOAD_BYTES;
  if((start_width==4 && start>MAX_UINT32) || (end_width==4 && end>MAX_UINT32))
    return EFI_BAD_BUFFER_SIZE;
  /* Same-sized data-only edits: no structural FDT relocation, pool allocation
   * or partially fallible setprop pair. Single-threaded stable-copy contract.
   */
  Store(start_ptr,start_width,start);Store(end_ptr,end_width,end);
  PbamImagePayloadPlan plan;
  EFI_STATUS status=PbamPublishImagePayload(Dt,Bytes,FdtPhys,current.image,
                                           live,Count+3,Arena,&plan);
  if(EFI_ERROR(status)){
    Store(start_ptr,start_width,old_start);Store(end_ptr,end_width,old_end);
    return status;
  }
  *Out=plan;return EFI_SUCCESS;
}
