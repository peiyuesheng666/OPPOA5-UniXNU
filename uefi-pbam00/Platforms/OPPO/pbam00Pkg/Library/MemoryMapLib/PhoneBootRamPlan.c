/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "PhoneBootRam.h"
#include <Library/BaseMemoryLib.h>
#include <libfdt.h>

STATIC BOOLEAN Valid(Span s) {
 return s.base && s.end>s.base && s.end<=0x100000000ULL;
}
STATIC BOOLEAN Enabled(CONST VOID *dt,int node) {
 int n;CONST CHAR8 *s=fdt_getprop(dt,node,"status",&n);
 return (!s && n==-FDT_ERR_NOTFOUND) ||
  (s && ((n==3 && !CompareMem(s,"ok",3)) ||
         (n==5 && !CompareMem(s,"okay",5))));
}
EFI_STATUS PbamPlanPhoneBootRam(CONST VOID *dt,UINTN bytes,UINT64 phys,
 Span image,CONST Span *live,unsigned count,Span arena,PbamPhoneBootRamPlan *out) {
 if(!out)return EFI_INVALID_PARAMETER;
 ZeroMem(out,sizeof *out);
 if(!dt || bytes<40 || bytes>SIZE_2MB || fdt_check_full(dt,bytes) ||
    bytes!=fdt_totalsize(dt) || !phys || (phys&7) ||
    phys>=0x100000000ULL || bytes>0x100000000ULL-phys ||
    !Valid(image) || ((image.base|image.end)&EFI_PAGE_MASK) ||
    !Valid(arena) || ((arena.base|arena.end)&EFI_PAGE_MASK) ||
    !live || !count || count>56)return EFI_INVALID_PARAMETER;
 Span busy[60];
 for(unsigned i=0;i<count;i++) {
  if(!Valid(live[i]))return EFI_INVALID_PARAMETER;
  busy[i]=live[i];
 }
 busy[count]=image;busy[count+1]=arena;
 busy[count+2]=(Span){0x8f600000ULL,0x90000000ULL};
 busy[count+3]=(Span){0xa0100000ULL,0xbff00000ULL};
 int memory=fdt_path_offset(dt,"/memory");
 int reserved=fdt_path_offset(dt,"/reserved-memory");
 if(memory<0 || reserved<0 || !Enabled(dt,0) ||
    !Enabled(dt,memory) || !Enabled(dt,reserved))return EFI_ACCESS_DENIED;
 unsigned checked=0;
 /* Bounded search over 366 possible 2MiB starts (including both guards). PbamCheckHandoff validates
  * board identity, complete /memory geometry, all reserve entries, initrd
  * and every live range on each proposal. A malformed tree is terminal.
  * Static/dynamic reservations are never inferred from a previous Recovery.
  */
 for(UINT64 base=PBAM_PHONE_BOOT_RAM_FLOOR;
     base+PBAM_PHONE_BOOT_RAM_BYTES+EFI_PAGE_SIZE<=PBAM_PHONE_BOOT_RAM_CEILING;
     base+=SIZE_2MB) {
  checked++;
  enum PbamResult fit=PbamCheckHandoff(dt,(unsigned)bytes,phys,busy,count+4,
    base-EFI_PAGE_SIZE,PBAM_PHONE_BOOT_RAM_BYTES+2*EFI_PAGE_SIZE);
  if(fit==PBAM_CONFLICT)continue;
  if(fit!=PBAM_OK)return EFI_ACCESS_DENIED;
  out->Ram=(PbamOwnedRamPlan){{base,base+PBAM_PHONE_BOOT_RAM_BYTES},arena,phys,bytes};
  out->Image=image;out->CandidatesChecked=checked;return EFI_SUCCESS;
 }
 return EFI_OUT_OF_RESOURCES;
}
