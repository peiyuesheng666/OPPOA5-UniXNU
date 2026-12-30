/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
/* Raw USB clock observation ONLY. Neither a DWC-access gate nor DMA/RAM grant.
 * Reading GCC itself still requires a separately reviewed hardware caller.
 * No polling, writes, clock enabling, reset or access to efuse is supplied.
 */
#include "ReadOnlyDwc3.h"
typedef struct {unsigned gdsc,bcr,master,iface;} PbamUsbClockFrame;
typedef struct {PbamUsbClockFrame frames[2];unsigned read_mask,flags;} PbamUsbClockSample;
#define PBAM_USBCLK_COMPLETE 1u
#define PBAM_USBCLK_IDENTICAL 2u
/* Deliberately no READY/ACCESSIBLE/SAFE/STOPPED flag. */
enum {PBAM_USBCLK_OK=1,PBAM_USBCLK_BAD_ARGUMENT=-1,PBAM_USBCLK_BAD_FDT=-2,
 PBAM_USBCLK_READ_FAILED=-3,PBAM_USBCLK_ONES_VALUE=-4,PBAM_USBCLK_CHANGED=-5};
/* libfdt's first-match lookup does not detect duplicate providers or aliases.
 * Bind both optional aliases if present and reject any other node carrying
 * this handle, including linux,phandle-only duplicates. */
static int PbamUsbClockUniqueProvider(const void *dt,int gcc,unsigned ph) {
 static const char *names[]={"phandle","linux,phandle"};
 for(unsigned i=0;i<2;i++){
  int n;const fdt32_t *v=fdt_getprop(dt,gcc,names[i],&n);
  if(v ? (n!=4 || fdt32_ld(v)!=ph) : n!=-FDT_ERR_NOTFOUND)return 0;
 }
 int at=-1,depth=0;
 while((at=fdt_next_node(dt,at,&depth))>=0){
  if(depth<0)break;
  if(at==gcc)continue;
  for(unsigned i=0;i<2;i++){
   int n;const fdt32_t *v=fdt_getprop(dt,at,names[i],&n);
   if(v && n==4 && fdt32_ld(v)==ph)return 0;
  }
 }
 return at==-FDT_ERR_NOTFOUND || (at>=0 && depth<0);
}
static int PbamUsbClockSelect(const void *dt,unsigned length) {
 (void)PbamDwc3Snapshot; /* shared selector helpers, not the DWC reader */
 if(!PbamDwc3Select(dt,length))return 0;
 int soc=fdt_path_offset(dt,"/soc");
 int gcc=fdt_path_offset(dt,"/soc/qcom,gcc@1800000");
 int usb=fdt_path_offset(dt,"/soc/ssusb@7000000");
 static const unsigned reg[]={0x01800000,0x80000,0xa4124,8},one[]={1};
 static const char compat[]="qcom,gcc-8953",names[]="cc_base\0efuse";
 if(gcc<0 || fdt_parent_offset(dt,gcc)!=soc || !PbamDwc3Enabled(dt,gcc) ||
    !PbamDwc3Compatible(dt,gcc,compat,sizeof(compat)) ||
    !PbamDwc3Words(dt,gcc,"reg",reg,4) ||
    !PbamDwc3Words(dt,gcc,"#clock-cells",one,1))return 0;
 int n;const void *v=fdt_getprop(dt,gcc,"reg-names",&n);
 if(!v || n!=(int)sizeof(names) || memcmp(v,names,sizeof(names)))return 0;
 unsigned ph=fdt_get_phandle(dt,gcc);
 if(!ph || ph==0xffffffffu || fdt_node_offset_by_phandle(dt,ph)!=gcc ||
    !PbamUsbClockUniqueProvider(dt,gcc,ph))return 0;
 /* These are archived dynamic-tree provider clock IDs, not mainline indices.
  * Do not guess or translate IDs from another edition/device. */
 unsigned clocks[]={ph,0xb3b4e2cb,ph,0xf7f4b314,ph,0xa800b65a,
                    ph,0xd0b65c92,ph,0xfad488ce,ph,0xccb7e26f};
 static const char clock_names[]="core_clk\0iface_clk\0utmi_clk\0sleep_clk\0xo\0cfg_ahb_clk";
 v=fdt_getprop(dt,usb,"clock-names",&n);
 return v && n==(int)sizeof(clock_names) && !memcmp(v,clock_names,sizeof(clock_names)) &&
  PbamDwc3Words(dt,usb,"clocks",clocks,12);
}
static int PbamUsbClockSnapshot(const void *dt,unsigned length,PbamDwc3Read32 read32,
 void *context,PbamUsbClockSample *out) {
 if(!out)return PBAM_USBCLK_BAD_ARGUMENT;
 memset(out,0,sizeof(*out));
 if(!read32)return PBAM_USBCLK_BAD_ARGUMENT;
 if(!PbamUsbClockSelect(dt,length))return PBAM_USBCLK_BAD_FDT;
 static const unsigned long long addresses[]={0x0183f078ULL,0x0183f070ULL,0x0183f000ULL,0x0183f038ULL};
 for(unsigned f=0;f<2;f++){
  unsigned *values[]={&out->frames[f].gdsc,&out->frames[f].bcr,&out->frames[f].master,&out->frames[f].iface};
  for(unsigned i=0;i<4;i++){
   unsigned v=0;
   if(read32(context,addresses[i],&v)!=1)return PBAM_USBCLK_READ_FAILED;
   *values[i]=v;out->read_mask|=1u<<(f*4+i);
   if(v==0xffffffffu)return PBAM_USBCLK_ONES_VALUE;
  }
 }
 out->flags=PBAM_USBCLK_COMPLETE;
 const PbamUsbClockFrame *a=&out->frames[0],*b=&out->frames[1];
 if(a->gdsc!=b->gdsc || a->bcr!=b->bcr || a->master!=b->master || a->iface!=b->iface)return PBAM_USBCLK_CHANGED;
 out->flags|=PBAM_USBCLK_IDENTICAL;
 /* OFF/reset/unknown values are still successful RAW observations; no claim
  * about DWC MMIO accessibility, clocks between samples, or DMA is inferred. */
 return PBAM_USBCLK_OK;
}
