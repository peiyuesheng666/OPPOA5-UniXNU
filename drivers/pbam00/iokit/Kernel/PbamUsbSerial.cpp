// SPDX-License-Identifier: BSD-2-Clause-Patent
// Bare-metal Qualcomm SDM450 (PBAM00) DWC3 + QUSB2 PHY USB 2.0 High-Speed
// CDC-ACM Virtual Serial Port + Interactive Read/Write Kernel Debug Console.
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <stddef.h>
#include <stdint.h>
#include "PbamSerialTx.h"
#include "PbamAdrenoDma.h"
#include "PbamAdrenoFirmwareFile.h"
#include "PbamAdrenoFirmwareUpload.h"
#include "PbamSmem11Xnu.h"
#include "PbamSmemResources.h"
#include <pexpert/device_tree.h>

// Same placement-new declaration used by XNU libkern safe_allocation.h.
void *operator new(size_t, void *) noexcept;

extern "C" vm_offset_t ml_io_map(vm_offset_t phys_addr, vm_size_t size);
extern "C" vm_size_t ml_nofault_copy(vm_offset_t virtsrc, vm_offset_t virtdst, vm_size_t size);
extern "C" int snprintf(char *str, size_t size, const char *format, ...);
extern "C" volatile uint64_t pbam_dslot_buf[32];

extern "C" void pbam_hid_debug_dump(void);
extern "C" void pbam_hid_inject_swipe(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1);
extern "C" void pbam_hid_inject_tap(uint32_t x, uint32_t y);
extern "C" volatile uint32_t pbam_mfb_begins, pbam_mfb_reg_calls;
extern "C" volatile uint32_t pbam_mfb_swaps;
extern "C" volatile uint32_t pbam_mfb_blits;
extern "C" volatile uint32_t pbam_mfb_reg_mask;
extern "C" volatile uint32_t pbam_mfb_en_mask;
extern "C" volatile uint32_t pbam_mfb_sel72_cnt;
extern "C" volatile uint32_t pbam_mfb_vbl_sent;
extern "C" volatile uint32_t pbam_mfb_vbl_err;
extern "C" volatile uint64_t pbam_mfb_sel_lo;
extern "C" volatile uint64_t pbam_mfb_sel_hi;
extern "C" void pbam_mfb_dump_calls(void);
extern "C" void * volatile pbam_bb_task;
extern "C" void * volatile pbam_sb_task;
extern "C" volatile uint32_t pbam_ipc_bb2sb_cnt;
extern "C" volatile uint32_t pbam_ipc_bb2sb_ids[8];
extern "C" volatile uint32_t pbam_ipc_bb2sb_szs[8];
extern "C" volatile uint32_t pbam_ipc_bb_user_cnt;
extern "C" volatile uint32_t pbam_ipc_bb2sb_rx_dequeued;
extern "C" volatile uint32_t pbam_ipc_bb2sb_rx_copied;
extern "C" volatile uint32_t pbam_ipc_bb2sb_rx_error;
extern "C" volatile uint32_t pbam_ipc_bb2sb_rx_short;
extern "C" volatile uint32_t pbam_ipc_bb2sb_rx_last_id;

extern "C" volatile uint32_t pbam_usb_stage;
extern "C" volatile uint32_t pbam_usb_id;
extern "C" volatile uint32_t pbam_usb_ev;
extern "C" volatile uint32_t pbam_usb_tx;
extern "C" volatile uint32_t pbam_usb_reboot_req;

volatile uint32_t pbam_usb_stage = 0;
volatile uint32_t pbam_usb_id = 0;
volatile uint32_t pbam_usb_ev = 0;
volatile uint32_t pbam_usb_tx = 0;
volatile uint32_t pbam_usb_reboot_req = 0;

// Telemetry imports
extern "C" volatile uint32_t pbam_touch_mode;
extern "C" void pbam_touch_bus_status(char *line, size_t capacity);
extern "C" void pbam_touch_controller_status(char *line, size_t capacity);
extern "C" void pbam_touch_state_status(char *line, size_t capacity);
extern "C" volatile uint32_t pbam_touch_ev;
extern "C" volatile uint32_t pbam_touch_coords;
extern "C" volatile uint32_t pbam_touch_x;
extern "C" volatile uint32_t pbam_touch_y;
extern "C" volatile uint32_t pbam_touch_tid;
extern "C" volatile uint32_t pbam_touch_st;
extern "C" volatile uint32_t pbam_hid_ready;
extern "C" volatile uint32_t pbam_hid_drv;
extern "C" volatile uint32_t pbam_hid_flags;
extern "C" volatile uint32_t pbam_hid_rcnt;
extern "C" volatile uint32_t pbam_hid_reports;
extern "C" volatile uint32_t pbam_hid_disp;
extern "C" volatile uint32_t pbam_hid_edge;
extern "C" volatile uint32_t pbam_hid_err;
extern "C" volatile uint32_t pbam_hid_tune;
extern "C" volatile uint32_t pbam_edge_err;

static PbamSerialTx g_tx = {};

extern "C" void pbam_usb_putc(char c) {
    g_tx.write(&c, true);
}

extern "C" void pbam_usb_puts(const char *s) {
    g_tx.write(s, false);
}

// Physical bases (verified from a5-live-fdt.dtb & stock emmc_appsboot.mbn)
static constexpr vm_offset_t GCC_PHYS     = 0x01800000u;
static constexpr vm_size_t   GCC_SIZE     = 0x50000u;
static constexpr vm_offset_t QUSB_PHYS    = 0x00079000u;
static constexpr vm_size_t   QUSB_SIZE    = 0x1000u;
static constexpr vm_offset_t AHB2PHY_PHYS = 0x0007e000u;
static constexpr vm_size_t   AHB2PHY_SIZE = 0x1000u;
static constexpr vm_offset_t DWC3_PHYS    = 0x07000000u;
static constexpr vm_size_t   DWC3_SIZE    = 0x100000u;

// GCC offsets
static constexpr uint32_t GCC_USB30_MASTER_CBCR     = 0x3f000u;
static constexpr uint32_t GCC_USB30_SLEEP_CBCR      = 0x3f004u;
static constexpr uint32_t GCC_USB30_MOCK_UTMI_CBCR  = 0x3f008u;
static constexpr uint32_t GCC_USB30_MASTER_CMD_RCGR = 0x3f00cu;
static constexpr uint32_t GCC_USB30_MASTER_CFG_RCGR = 0x3f010u;
static constexpr uint32_t GCC_USB30_MOCK_CMD_RCGR   = 0x3f020u;
static constexpr uint32_t GCC_USB30_MOCK_CFG_RCGR   = 0x3f024u;
static constexpr uint32_t GCC_SYS_NOC_USB3_AXI_CBCR = 0x3f038u;
static constexpr uint32_t GCC_USB30_AUX_CBCR        = 0x3f044u;
static constexpr uint32_t GCC_USB30_AUX_CMD_RCGR    = 0x3f05cu;
static constexpr uint32_t GCC_USB30_AUX_CFG_RCGR    = 0x3f060u;
static constexpr uint32_t GCC_USB30_BCR             = 0x3f070u;
static constexpr uint32_t GCC_USB30_GDSCR           = 0x3f078u;
static constexpr uint32_t GCC_USB_PHY_CFG_AHB_CBCR  = 0x3f080u;
static constexpr uint32_t GCC_QUSB2_PHY_REF_CLK     = 0x41030u;
static constexpr uint32_t GCC_QUSB2_PHY_BCR         = 0x4103cu;

// QSCRATCH offsets
static constexpr uint32_t QSCRATCH_OFF        = 0xf8800u;
static constexpr uint32_t QSCRATCH_GEN_CFG    = 0x008u;
static constexpr uint32_t QSCRATCH_RAM1       = 0x00cu;
static constexpr uint32_t QSCRATCH_HS_CTRL    = 0x010u;
static constexpr uint32_t QSCRATCH_HS_COMMON  = 0x0ecu;

// DWC3 Core offsets
static constexpr uint32_t DWC3_GSBUSCFG0      = 0xc100u;
static constexpr uint32_t DWC3_GCTL           = 0xc110u;
static constexpr uint32_t DWC3_GSNPSID        = 0xc120u;
static constexpr uint32_t DWC3_GUSB2PHYCFG0   = 0xc200u;
static constexpr uint32_t DWC3_GUSB3PIPECTL0  = 0xc2c0u;
static constexpr uint32_t DWC3_GEVNTADRLO0    = 0xc400u;
static constexpr uint32_t DWC3_GEVNTADRHI0    = 0xc404u;
static constexpr uint32_t DWC3_GEVNTSIZ0      = 0xc408u;
static constexpr uint32_t DWC3_GEVNTCOUNT0    = 0xc40cu;
static constexpr uint32_t DWC3_DCFG           = 0xc700u;
static constexpr uint32_t DWC3_DCTL           = 0xc704u;
static constexpr uint32_t DWC3_DEVTEN         = 0xc708u;
static constexpr uint32_t DWC3_DSTS           = 0xc70cu;
static constexpr uint32_t DWC3_DALEPENA       = 0xc720u;
static constexpr uint32_t DWC3_DEPCMD_BASE    = 0xc800u;

// DWC3 commands
static constexpr uint32_t DEPCMD_DEPCFG       = 0x01u;
static constexpr uint32_t DEPCMD_DEPXFERCFG   = 0x02u;
static constexpr uint32_t DEPCMD_DEPCSTALL    = 0x04u;
static constexpr uint32_t DEPCMD_DEPSTRTXFER  = 0x06u;
static constexpr uint32_t DEPCMD_DEPENDXFER   = 0x08u;
static constexpr uint32_t DEPCMD_DEPSTARTCFG  = 0x09u;
static constexpr uint32_t DEPCMD_CMDACT       = (1u << 10);

static constexpr uint32_t EP_PHYS_0_OUT       = 0u;
static constexpr uint32_t EP_PHYS_0_IN        = 1u;
static constexpr uint32_t EP_PHYS_1_IN        = 3u;
static constexpr uint32_t EP_PHYS_2_OUT       = 4u;
static constexpr uint32_t EP_PHYS_2_IN        = 5u;

// DMA layout
static constexpr uint32_t DMA_SIZE            = 16384u;
static constexpr uint32_t DMA_EVT_OFF         = 0x0000u;
static constexpr uint32_t DMA_EVT_SIZE        = 4096u;
static constexpr uint32_t DMA_TRB_EP0_SETUP   = 0x1000u;
static constexpr uint32_t DMA_TRB_EP0_DATA    = 0x1010u;
static constexpr uint32_t DMA_TRB_EP0_STATUS  = 0x1020u;
static constexpr uint32_t DMA_TRB_BULK_OUT    = 0x1030u;
static constexpr uint32_t DMA_TRB_BULK_IN     = 0x1040u;
static constexpr uint32_t DMA_BUF_SETUP       = 0x1200u;
static constexpr uint32_t DMA_BUF_EP0         = 0x1300u;
static constexpr uint32_t DMA_BUF_BULK_OUT    = 0x1800u;
static constexpr uint32_t DMA_BUF_BULK_IN     = 0x2000u;

struct __attribute__((packed)) Dwc3Trb {
    uint32_t bpl;
    uint32_t bph;
    uint32_t size;
    uint32_t ctrl;
};

static constexpr uint32_t TRB_HWO          = (1u << 0);
static constexpr uint32_t TRB_LST          = (1u << 1);
static constexpr uint32_t TRB_IOC          = (1u << 11);
static constexpr uint32_t TRBCTL_NORMAL    = (1u << 4);
static constexpr uint32_t TRBCTL_CSETUP    = (2u << 4);
static constexpr uint32_t TRBCTL_CSTATUS2  = (3u << 4);
static constexpr uint32_t TRBCTL_CSTATUS3  = (4u << 4);
static constexpr uint32_t TRBCTL_CDATA     = (5u << 4);

static vm_offset_t g_gcc = 0;
static vm_offset_t g_qusb = 0;
static vm_offset_t g_ahb2phy = 0;
static vm_offset_t g_dwc3 = 0;
static vm_offset_t g_qscratch = 0;

static vm_offset_t g_mmio_cache_pa = 0;
static vm_offset_t g_mmio_cache_va = 0;

static IOBufferMemoryDescriptor *g_dma_md = nullptr;
static uint8_t *g_dma_va = nullptr;
static uint32_t g_dma_pa = 0;

static uint32_t g_evt_pos = 0;
static uint32_t g_ep_rsc[6] = {0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu};
static uint16_t g_bulk_mps = 512u;
static uint8_t  g_configured = 0;
static uint8_t  g_bulk_out_busy = 0;
static uint8_t  g_bulk_in_busy = 0;
static uint8_t  g_touch_trace = 0;
static uint8_t  g_hb_enabled = 1;
static uint8_t  g_flush_fast = 0;

enum Ep0State {
    EP0_SETUP = 0,
    EP0_DATA_IN,
    EP0_DATA_OUT,
    EP0_STATUS_IN,
    EP0_STATUS_OUT,
};
static Ep0State g_ep0_state = EP0_SETUP;
static uint8_t  g_ep0_status_queued = 0;
static uint8_t  g_ep0_pending_req = 0;
static uint8_t  g_ep0_pending_addr = 0;
static uint8_t  g_line_coding[7] = { 0x00, 0xc2, 0x01, 0x00, 0x00, 0x00, 0x08 };
static char     g_cmd_buf[128];
static uint32_t g_cmd_len = 0;

static volatile int g_usb_started = 0;

static inline uint32_t rd32(vm_offset_t base, uint32_t off) {
    uint32_t v = *(volatile uint32_t *)(uintptr_t)(base + off);
    __asm__ volatile("dsb sy" ::: "memory");
    return v;
}

static inline void wr32(vm_offset_t base, uint32_t off, uint32_t val) {
    *(volatile uint32_t *)(uintptr_t)(base + off) = val;
    __asm__ volatile("dsb sy" ::: "memory");
}

static inline void dcache_clean(const void *addr, uint32_t len) {
    uintptr_t p = (uintptr_t)addr & ~63ULL;
    uintptr_t end = (uintptr_t)addr + len;
    while (p < end) {
        __asm__ volatile("dc cvac, %0" :: "r"(p) : "memory");
        p += 64;
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

static inline void dcache_inval(void *addr, uint32_t len) {
    uintptr_t p = (uintptr_t)addr & ~63ULL;
    uintptr_t end = (uintptr_t)addr + len;
    while (p < end) {
        __asm__ volatile("dc civac, %0" :: "r"(p) : "memory");
        p += 64;
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

static inline void udelay(uint32_t us) { IODelay(us); }

static inline uint64_t now_ms(void) {
    uint64_t cnt = 0;
    __asm__ volatile("mrs %0, cntpct_el0" : "=r"(cnt));
    return cnt / 19200ULL;
}

static inline void bcopy_local(void *dst, const void *src, uint32_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (uint32_t i = 0; i < n; i++) d[i] = s[i];
}

// USB 2.0 CDC-ACM Descriptors
static const uint8_t kDeviceDesc[18] = {
    18, 0x01, 0x00, 0x02, 0x02, 0x00, 0x00, 64,
    0x25, 0x05, 0xa7, 0xa4, 0x00, 0x01, 1, 2, 3, 1
};

static const uint8_t kDevQualDesc[10] = {
    10, 0x06, 0x00, 0x02, 0x02, 0x00, 0x00, 64, 1, 0
};

static uint8_t kConfigDesc[67] = {
    9, 0x02, 67, 0, 2, 1, 0, 0x80, 250,
    9, 0x04, 0, 0, 1, 0x02, 0x02, 0x01, 0,
    5, 0x24, 0x00, 0x10, 0x01,
    5, 0x24, 0x01, 0x00, 1,
    4, 0x24, 0x02, 0x02,
    5, 0x24, 0x06, 0, 1,
    7, 0x05, 0x81, 0x03, 16, 0, 9,
    9, 0x04, 1, 0, 2, 0x0a, 0x00, 0x00, 0,
    // Endpoint 2 OUT (0x02): Bulk (7) -> offset 57:58 MPS
    7, 0x05, 0x02, 0x02, 0x00, 0x02, 0,
    // Endpoint 2 IN (0x82): Bulk (7) -> offset 64:65 MPS
    7, 0x05, 0x82, 0x02, 0x00, 0x02, 0,
};

static uint32_t build_string_desc(uint8_t *dst, const char *ascii) {
    uint32_t n = 0;
    while (ascii[n] && n < 30u) {
        dst[2 + n * 2] = (uint8_t)ascii[n];
        dst[3 + n * 2] = 0;
        n++;
    }
    dst[0] = (uint8_t)(2 + n * 2);
    dst[1] = 0x03;
    return 2 + n * 2;
}

static uint32_t dwc3_ep_cmd(uint32_t ep, uint32_t cmd, uint32_t p0, uint32_t p1, uint32_t p2) {
    uint32_t base = DWC3_DEPCMD_BASE + ep * 16u;
    wr32(g_dwc3, base + 0x00u, p2);
    wr32(g_dwc3, base + 0x04u, p1);
    wr32(g_dwc3, base + 0x08u, p0);
    wr32(g_dwc3, base + 0x0cu, cmd | DEPCMD_CMDACT);
    uint32_t v = 0;
    for (int i = 0; i < 10000; i++) {
        v = rd32(g_dwc3, base + 0x0cu);
        if ((v & DEPCMD_CMDACT) == 0u) break;
        udelay(1);
    }
    return v;
}

static void dwc3_ep_cfg(uint32_t ep, uint32_t ep_type, uint32_t mps, uint32_t fifo, uint32_t action, uint32_t binterval_m1, bool is_ep0) {
    uint32_t p0 = (ep_type << 1) | (mps << 3) | (fifo << 17) | (action << 30);
    uint32_t p1 = (1u << 8) | (ep << 25) | (binterval_m1 << 16);
    if (is_ep0) p1 |= (1u << 10);
    (void)dwc3_ep_cmd(ep, DEPCMD_DEPCFG, p0, p1, 0);
    if (action == 0u) {
        (void)dwc3_ep_cmd(ep, DEPCMD_DEPXFERCFG, 1u, 0, 0);
    }
}

static void dwc3_start_xfer(uint32_t ep, uint32_t trb_off, uint32_t buf_off, uint32_t len, uint32_t ctrl) {
    Dwc3Trb *trb = (Dwc3Trb *)(g_dma_va + trb_off);
    trb->bpl = g_dma_pa + buf_off;
    trb->bph = 0;
    trb->size = len & 0x00ffffffu;
    trb->ctrl = ctrl | TRB_HWO | TRB_LST | TRB_IOC;
    dcache_clean(trb, sizeof(Dwc3Trb));
    uint32_t res = dwc3_ep_cmd(ep, DEPCMD_DEPSTRTXFER, 0, g_dma_pa + trb_off, 0);
    g_ep_rsc[ep] = (res >> 16) & 0x7fu;
}

static void dwc3_end_xfer(uint32_t ep) {
    if (g_ep_rsc[ep] != 0xffu) {
        (void)dwc3_ep_cmd(ep, DEPCMD_DEPENDXFER | (g_ep_rsc[ep] << 16) | (1u << 11), 0, 0, 0);
        g_ep_rsc[ep] = 0xffu;
    }
}

static void ep0_arm_setup(void) {
    g_ep0_state = EP0_SETUP;
    g_ep0_status_queued = 0;
    g_ep0_pending_req = 0;
    dcache_inval(g_dma_va + DMA_BUF_SETUP, 64);
    dwc3_start_xfer(EP_PHYS_0_OUT, DMA_TRB_EP0_SETUP, DMA_BUF_SETUP, 8u, TRBCTL_CSETUP);
}

static void ep0_send_data(const void *data, uint32_t len) {
    if (len > 1024u) len = 1024u;
    if (len) {
        bcopy_local(g_dma_va + DMA_BUF_EP0, data, len);
        dcache_clean(g_dma_va + DMA_BUF_EP0, len);
    }
    g_ep0_state = EP0_DATA_IN;
    dwc3_start_xfer(EP_PHYS_0_IN, DMA_TRB_EP0_DATA, DMA_BUF_EP0, len, TRBCTL_CDATA);
}

static void ep0_queue_status(bool is_in, bool is_3stage) {
    if (g_ep0_status_queued) return;
    g_ep0_status_queued = 1;
    uint32_t ep = is_in ? EP_PHYS_0_IN : EP_PHYS_0_OUT;
    uint32_t ctl = is_3stage ? TRBCTL_CSTATUS3 : TRBCTL_CSTATUS2;
    g_ep0_state = is_in ? EP0_STATUS_IN : EP0_STATUS_OUT;
    dwc3_start_xfer(ep, DMA_TRB_EP0_STATUS, DMA_BUF_EP0, 0u, ctl);
}

static void ep0_stall(void) {
    (void)dwc3_ep_cmd(EP_PHYS_0_OUT, DEPCMD_DEPCSTALL, 0, 0, 0);
    ep0_arm_setup();
}

static void bulk_arm_out(void) {
    g_bulk_out_busy = 1;
    dcache_inval(g_dma_va + DMA_BUF_BULK_OUT, 512);
    dwc3_start_xfer(EP_PHYS_2_OUT, DMA_TRB_BULK_OUT, DMA_BUF_BULK_OUT, 512u, TRBCTL_NORMAL);
}

static void bulk_try_tx(void) {
    if (!g_configured || g_bulk_in_busy) return;
    char tmp[512];
    uint32_t n = g_tx.pop(tmp, (uint32_t)g_bulk_mps);
    if (!n) return;
    bcopy_local(g_dma_va + DMA_BUF_BULK_IN, tmp, n);
    dcache_clean(g_dma_va + DMA_BUF_BULK_IN, n);
    g_bulk_in_busy = 1;
    pbam_usb_tx = pbam_usb_tx + n;
    dwc3_start_xfer(EP_PHYS_2_IN, DMA_TRB_BULK_IN, DMA_BUF_BULK_IN, n, TRBCTL_NORMAL);
}

static void configure_data_eps(void) {
    if (g_configured) {
        dwc3_end_xfer(EP_PHYS_1_IN);
        dwc3_end_xfer(EP_PHYS_2_OUT);
        dwc3_end_xfer(EP_PHYS_2_IN);
    }
    (void)dwc3_ep_cmd(EP_PHYS_0_OUT, DEPCMD_DEPSTARTCFG | (2u << 16), 0, 0, 0);
    dwc3_ep_cfg(EP_PHYS_1_IN, 3u, 16u, 1u, 0u, 8u, false);
    dwc3_ep_cfg(EP_PHYS_2_OUT, 2u, g_bulk_mps, 0u, 0u, 0u, false);
    dwc3_ep_cfg(EP_PHYS_2_IN, 2u, g_bulk_mps, 2u, 0u, 0u, false);
    wr32(g_dwc3, DWC3_DALEPENA, (1u << EP_PHYS_0_OUT) | (1u << EP_PHYS_0_IN) |
                                (1u << EP_PHYS_1_IN) | (1u << EP_PHYS_2_OUT) |
                                (1u << EP_PHYS_2_IN));
    g_configured = 1;
    g_bulk_in_busy = 0;
    pbam_usb_stage = 7u;
    bulk_arm_out();
    pbam_usb_puts("\n[PBAM00] R/W DEBUG CONSOLE ONLINE (type 'help')\n");
}

static void handle_setup(void) {
    dcache_inval(g_dma_va + DMA_BUF_SETUP, 64);
    const uint8_t *s = g_dma_va + DMA_BUF_SETUP;
    uint8_t bmType = s[0];
    uint8_t bReq = s[1];
    uint16_t wVal = (uint16_t)(s[2] | ((uint16_t)s[3] << 8));
    uint16_t wLen = (uint16_t)(s[6] | ((uint16_t)s[7] << 8));
    uint8_t reqType = bmType & 0x60u;

    if (reqType == 0x00u) {
        switch (bReq) {
        case 0x06u: {
            uint8_t dtype = (uint8_t)(wVal >> 8);
            uint8_t didx = (uint8_t)(wVal & 0xffu);
            uint8_t tmp[96];
            const uint8_t *ptr = nullptr;
            uint32_t dlen = 0;
            if (dtype == 0x01u) {
                ptr = kDeviceDesc;
                dlen = sizeof(kDeviceDesc);
            } else if (dtype == 0x02u) {
                kConfigDesc[57] = (uint8_t)(g_bulk_mps & 0xffu);
                kConfigDesc[58] = (uint8_t)((g_bulk_mps >> 8) & 0xffu);
                kConfigDesc[64] = (uint8_t)(g_bulk_mps & 0xffu);
                kConfigDesc[65] = (uint8_t)((g_bulk_mps >> 8) & 0xffu);
                ptr = kConfigDesc;
                dlen = sizeof(kConfigDesc);
            } else if (dtype == 0x06u) {
                ptr = kDevQualDesc;
                dlen = sizeof(kDevQualDesc);
            } else if (dtype == 0x03u) {
                if (didx == 0) {
                    tmp[0] = 4; tmp[1] = 3; tmp[2] = 0x09; tmp[3] = 0x04;
                    ptr = tmp; dlen = 4;
                } else if (didx == 1) {
                    ptr = tmp; dlen = build_string_desc(tmp, "PBAM00");
                } else if (didx == 2) {
                    ptr = tmp; dlen = build_string_desc(tmp, "PBAM00 XNU Serial");
                } else if (didx == 3) {
                    ptr = tmp; dlen = build_string_desc(tmp, "b658f72c");
                }
            }
            if (!ptr) { ep0_stall(); return; }
            if (dlen > wLen) dlen = wLen;
            ep0_send_data(ptr, dlen);
            return;
        }
        case 0x05u: {
            uint8_t addr = (uint8_t)(wVal & 0x7fu);
            uint32_t dcfg = rd32(g_dwc3, DWC3_DCFG);
            dcfg = (dcfg & ~(0x7fu << 3)) | ((uint32_t)addr << 3);
            wr32(g_dwc3, DWC3_DCFG, dcfg);
            g_ep0_pending_addr = addr;
            if (pbam_usb_stage < 6u) pbam_usb_stage = 6u;
            ep0_queue_status(true, false);
            return;
        }
        case 0x09u: {
            if ((wVal & 0xffu) == 1u) {
                configure_data_eps();
            } else {
                g_configured = 0;
                wr32(g_dwc3, DWC3_DALEPENA, 0x3u);
            }
            ep0_queue_status(true, false);
            return;
        }
        case 0x00u: {
            uint8_t z[2] = { 0, 0 };
            ep0_send_data(z, (wLen < 2u) ? wLen : 2u);
            return;
        }
        case 0x01u:
        case 0x03u:
        case 0x0bu:
            ep0_queue_status(true, false);
            return;
        default:
            ep0_stall();
            return;
        }
    } else if (reqType == 0x20u) {
        if (bReq == 0x20u) {
            g_ep0_pending_req = 0x20u;
            uint32_t len = (wLen <= 64u) ? wLen : 7u;
            g_ep0_state = EP0_DATA_OUT;
            dcache_inval(g_dma_va + DMA_BUF_EP0, 64);
            dwc3_start_xfer(EP_PHYS_0_OUT, DMA_TRB_EP0_DATA, DMA_BUF_EP0, len, TRBCTL_CDATA);
            return;
        } else if (bReq == 0x21u) {
            uint32_t len = (wLen < 7u) ? wLen : 7u;
            ep0_send_data(g_line_coding, len);
            return;
        } else if (bReq == 0x22u) {
            ep0_queue_status(true, false);
            return;
        }
    }
    ep0_stall();
}

// --- Interactive Read/Write Kernel Debug Console ---
static bool str_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a++ != *b++) return false;
    }
    return *a == *b;
}

static bool parse_u64_hex(const char *s, uint64_t *out) {
    if (!s || !*s) return false;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    if (!*s) return false;
    uint64_t v = 0;
    while (*s) {
        char c = *s++;
        uint64_t d;
        if (c >= '0' && c <= '9') d = (uint64_t)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (uint64_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (uint64_t)(c - 'A' + 10);
        else return false;
        v = (v << 4) | d;
    }
    *out = v;
    return true;
}

static bool parse_u32_dec(const char *s, uint32_t *out) {
    if (!s || !*s) return false;
    uint32_t v = 0;
    while (*s) {
        char c = *s++;
        if (c < '0' || c > '9') return false;
        v = v * 10u + (uint32_t)(c - '0');
    }
    *out = v;
    return true;
}

static void emit_status(const char *tag) {
    char line[256];
    snprintf(line, sizeof(line),
        "[%s] up=%llums TPD:%c ev=%u c=%u (%u,%u) tid=%u st=%u HID:rdy=%u drv=%u fl=%02x rcnt=%u rpt=%u disp=%u edge=%u err=%x USB:st=%u ev=%u tx=%u\n",
        tag,
        (unsigned long long)now_ms(),
        (char)(pbam_touch_mode ? pbam_touch_mode : 'F'),
        pbam_touch_ev, pbam_touch_coords,
        pbam_touch_x & 0xfffu, pbam_touch_y & 0xfffu, pbam_touch_tid, pbam_touch_st,
        pbam_hid_ready & 1u, pbam_hid_drv & 1u,
        pbam_hid_flags & 0xffu, pbam_hid_rcnt,
        pbam_hid_reports, pbam_hid_disp, pbam_hid_edge, pbam_hid_err & 0xffffu,
        pbam_usb_stage, pbam_usb_ev, pbam_usb_tx);
    pbam_usb_puts(line);
    if (g_touch_trace && pbam_touch_mode == 'G' && str_eq(tag, "PBAM00")) {
        pbam_touch_bus_status(line, sizeof(line));
        pbam_usb_puts(line);
        pbam_touch_controller_status(line, sizeof(line));
        pbam_usb_puts(line);
        pbam_touch_state_status(line, sizeof(line));
        pbam_usb_puts(line);
    }
}

// Each atomic is an independent diagnostic snapshot, not a coherent message.
static void emit_ipc_rx(void) {
    char ln[160];
    snprintf(ln, sizeof(ln),
             "[IPCRX] dequeued=%u copied=%u error=%u short=%u last_id=%u ui=unverified\n",
             __atomic_load_n(&pbam_ipc_bb2sb_rx_dequeued, __ATOMIC_RELAXED),
             __atomic_load_n(&pbam_ipc_bb2sb_rx_copied, __ATOMIC_RELAXED),
             __atomic_load_n(&pbam_ipc_bb2sb_rx_error, __ATOMIC_RELAXED),
             __atomic_load_n(&pbam_ipc_bb2sb_rx_short, __ATOMIC_RELAXED),
             __atomic_load_n(&pbam_ipc_bb2sb_rx_last_id, __ATOMIC_RELAXED));
    pbam_usb_puts(ln);
}

static void emit_fb(void) {
    char ln[192];
    snprintf(ln, sizeof(ln), "[FB] swaps=%u blits=%u tx_drop=%u begins=%u reg_calls=%u\n",
             pbam_mfb_swaps, pbam_mfb_blits, __atomic_load_n(&g_tx.dropped, __ATOMIC_RELAXED),
             pbam_mfb_begins, pbam_mfb_reg_calls);
    pbam_usb_puts(ln);
    snprintf(ln, sizeof(ln),
             "[VBL] reg=0x%x en=0x%x s72=%u sent=%u err=0x%x sel=0x%016llx:0x%016llx\n",
             pbam_mfb_reg_mask, pbam_mfb_en_mask, pbam_mfb_sel72_cnt,
             pbam_mfb_vbl_sent, pbam_mfb_vbl_err,
             (unsigned long long)pbam_mfb_sel_hi,
             (unsigned long long)pbam_mfb_sel_lo);
    pbam_usb_puts(ln);
    uint32_t bc = pbam_ipc_bb2sb_cnt;
    uint32_t i0 = (bc - 1u) & 7u, i1 = (bc - 2u) & 7u, i2 = (bc - 3u) & 7u, i3 = (bc - 4u) & 7u;
    snprintf(ln, sizeof(ln),
             "[IPC] bb=0x%llx sb=0x%llx bb2sb_attempt=%u bbu_attempt=%u last=%u/%u,%u/%u,%u/%u,%u/%u\n",
             (unsigned long long)(uintptr_t)pbam_bb_task,
             (unsigned long long)(uintptr_t)pbam_sb_task,
             bc, pbam_ipc_bb_user_cnt,
             bc >= 1u ? pbam_ipc_bb2sb_ids[i0] : 0u, bc >= 1u ? pbam_ipc_bb2sb_szs[i0] : 0u,
             bc >= 2u ? pbam_ipc_bb2sb_ids[i1] : 0u, bc >= 2u ? pbam_ipc_bb2sb_szs[i1] : 0u,
             bc >= 3u ? pbam_ipc_bb2sb_ids[i2] : 0u, bc >= 3u ? pbam_ipc_bb2sb_szs[i2] : 0u,
             bc >= 4u ? pbam_ipc_bb2sb_ids[i3] : 0u, bc >= 4u ? pbam_ipc_bb2sb_szs[i3] : 0u);
    pbam_usb_puts(ln);
    emit_ipc_rx();
    pbam_mfb_dump_calls();
}

// Single owner: the USB kernel thread. Storage and successful DMA allocations
// live until reboot; there is intentionally no release/reset command. A future
// hardware owner must retire GPU/SMMU access before adding any destruction path.
static void stage_gpu_memory(void) {
    alignas(PbamAdrenoBootstrapMemory) static unsigned char storage[sizeof(PbamAdrenoBootstrapMemory)];
    static PbamAdrenoBootstrapMemory *memory = nullptr;
    if (memory) {
        pbam_usb_puts(memory->staged() ?
            "[GPU-STAGE] retained cpu_prepared=1 execution=unverified\n" :
            "[GPU-STAGE] previous DMA attempt failed; reboot required; execution=unverified\n");
        return;
    }
    PbamAdrenoFirmwareFile pm4, pfp;
    int error = pm4.load(PbamAdrenoFirmwareFile::Kind::Pm4);
    const char *name = "pm4";
    if (!error) { name = "pfp"; error = pfp.load(PbamAdrenoFirmwareFile::Kind::Pfp); }
    char line[192];
    if (error) {
        snprintf(line, sizeof(line), "[GPU-STAGE] input=%s errno=%d cpu_prepared=0 execution=unverified\n", name, error);
        pbam_usb_puts(line);
        return;  // Missing/unusable disk inputs may be corrected before retry.
    }
    memory = new (storage) PbamAdrenoBootstrapMemory;
    // Constrain allocations below 4 GiB; this does not assert SMMU capability.
    const IOReturn result = memory->stage(pm4.data(), pm4.size(), pfp.data(), pfp.size(), 32u);
    snprintf(line, sizeof(line), "[GPU-STAGE] rc=0x%08x cpu_prepared=%u root=0x%llx pm4_words=%u pfp_words=%u execution=unverified\n",
        static_cast<unsigned>(result), memory->staged() ? 1u : 0u,
        static_cast<unsigned long long>(memory->rootPhysical()), memory->pm4Words(), memory->pfpWords());
    pbam_usb_puts(line);
}

// Protocol lines fit the existing 128-byte console buffer (32 payload bytes).
static void handle_gpu_firmware(char **tok, int nt) {
    alignas(PbamAdrenoFirmwareUpload) static unsigned char storage[sizeof(PbamAdrenoFirmwareUpload)];
    static PbamAdrenoFirmwareUpload *upload = nullptr;
    if (!upload) upload = new (storage) PbamAdrenoFirmwareUpload;
    int error = EINVAL;
    const char *op = "usage";
    if (nt == 3 && str_eq(tok[2], "status")) { op = "status"; error = 0; }
    else if (nt == 3 && str_eq(tok[2], "abort")) { op = "abort"; upload->abort(); error = 0; }
    else if (nt == 3 && str_eq(tok[2], "commit")) { op = "commit"; error = upload->commit(); }
    else if (nt == 4 && str_eq(tok[2], "begin")) {
        op = "begin";
        if (str_eq(tok[3], "pm4")) error = upload->begin(PbamAdrenoFirmwareFile::Kind::Pm4);
        else if (str_eq(tok[3], "pfp")) error = upload->begin(PbamAdrenoFirmwareFile::Kind::Pfp);
    } else if (nt == 5 && str_eq(tok[2], "data")) {
        op = "data";
        uint64_t offset = 0;
        unsigned chars = 0;
        while (chars < 7u && tok[3][chars]) ++chars;
        if (chars <= 6u && parse_u64_hex(tok[3], &offset) && offset <= 19572u)
            error = upload->append(static_cast<uint32_t>(offset), tok[4]);
    }
    char line[160];
    snprintf(line, sizeof(line), "[GPU-FW] op=%s errno=%d active=%u received=%u expected=%u readback=0 execution=unverified\n",
        op, error, upload->active() ? 1u : 0u, static_cast<unsigned>(upload->received()),
        static_cast<unsigned>(upload->expected()));
    pbam_usb_puts(line);
}

// --- Explicit allocator-header diagnostic (USB kernel thread only) ---
struct PbamSmemDeviceTree {
    bool get(const char *path, const char *key, const void *&data, size_t &bytes) {
        data = nullptr; bytes = 0;
        DTEntry entry = nullptr;
        unsigned int size = 0;
        if (SecureDTLookupEntry(nullptr, path, &entry) != kSuccess || !entry ||
            SecureDTGetProperty(entry, key, &data, &size) != kSuccess) return false;
        bytes = size;
        return data != nullptr;
    }
};

// Sole APPS allocation-lock client today. ALL future local S:3 users must use
// this same gate (or move ownership to one shared service), never a second lock.
// Init and commands run only on the sole sleepable USB kernel thread. Objects
// remain resident until reboot; faulted/inherited remote ownership is not reset.
static PbamSmem11Xnu *shared_smem_capture(const PbamSmemResources::Config &resources,
                                           IOReturn &result) {
    using Capture = PbamSmem11Xnu;
    alignas(Capture) static unsigned char storage[sizeof(Capture)];
    static Capture *capture = nullptr;
    static IOSimpleLock *allLocalUsers = nullptr;
    static IOReturn mapResult = kIOReturnNotReady;
    if (!capture) {
        allLocalUsers = IOSimpleLockAlloc();
        if (!allLocalUsers) { result = kIOReturnNotReady; return nullptr; }
        capture = new (storage) Capture(*allLocalUsers);
        mapResult = capture->create({resources.lockPhysical, resources.lockBytes, resources.locks},
                                    resources.regions, 2u);
    }
    result = mapResult;
    return capture;
}

// Describe the recorded create failure, not memory contents. Shared by both
// commands; reporting never retries a failed map or acquires the remote lock.
static void emit_smem_mapping_failure(const char *source, IOReturn result,
                                     const PbamSmem11Xnu *capture) {
    char line[320];
    snprintf(line, sizeof(line),
        "[%s] mapping_rc=0x%08x stage=%s capture=not_attempted metadata=not_attempted retry=after_reboot ownership=unproven transport=unverified\n",
        source, static_cast<unsigned>(result),
        capture ? capture->createStageName() : "local_lock_allocation");
    pbam_usb_puts(line);
    if (!capture) return;
    const auto &d = capture->createDiagnostic();
    snprintf(line, sizeof(line),
        "[%s] mapping_pages header=0x%llx+0x%llx lock=0x%llx+0x%llx ram=0x%llx+0x%llx scope=geometry_only no_smem_read=1\n",
        source,
        static_cast<unsigned long long>(d.headerPages.physical),
        static_cast<unsigned long long>(d.headerPages.bytes),
        static_cast<unsigned long long>(d.lockPage.physical),
        static_cast<unsigned long long>(d.lockPage.bytes),
        static_cast<unsigned long long>(d.ram.physical),
        static_cast<unsigned long long>(d.ram.bytes));
    pbam_usb_puts(line);
}

static void emit_smem_metadata(void) {
    PbamSmemDeviceTree dt;
    PbamSmemResources::Config resources;
    if (!PbamSmemResources::load(dt, resources)) {
        pbam_usb_puts("[SMEM] resource_contract=missing_or_mismatched capture=not_attempted transport=unverified\n");
        return;
    }
    using Capture = PbamSmem11Xnu;
    using Snapshot = Capture::Snapshot;
    // The >8KiB snapshot MUST be resident heap storage, never a kernel stack
    // local. It is private to this command and freed after every result path.
    void *allocation = IOMallocZero(sizeof(Snapshot));
    if (!allocation) {
        pbam_usb_puts("[SMEM] snapshot_allocation=failed capture=not_attempted transport=unverified\n");
        return;
    }
    Snapshot *snapshot = new (allocation) Snapshot;
    IOReturn mapResult = kIOReturnNotReady;
    Capture *capture = shared_smem_capture(resources, mapResult);
    if (!capture) {
        pbam_usb_puts("[SMEM] local_lock_allocation=failed capture=not_attempted transport=unverified\n");
        snapshot->~Snapshot(); IOFree(allocation, sizeof(Snapshot));
        return;
    }
    char line[192];
    if (mapResult != kIOReturnSuccess) {
        emit_smem_mapping_failure("SMEM", mapResult, capture);
    } else {
        const auto result = capture->tryCapture(*snapshot);
        const char *name = "not_ready";
        switch (result) {
        case Capture::Result::Ok: name = "ok"; break;
        case Capture::Result::LocalBusy: name = "local_busy"; break;
        case Capture::Result::RemoteBusy: name = "remote_busy"; break;
        case Capture::Result::LostOwnership: name = "lost_ownership"; break;
        case Capture::Result::Faulted: name = "faulted"; break;
        case Capture::Result::InvalidHeader: name = "invalid_header"; break;
        default: break;
        }
        snprintf(line, sizeof(line), "[SMEM] capture=%s header_bytes=%u scope=allocator_only transport=unverified\n",
                 name, static_cast<unsigned>(snapshot->view().bytes));
        pbam_usb_puts(line);
        if (result == Capture::Result::Ok) {
            // 13/266 are table allocations; 18/342 are recorded candidate IDs,
            // not a claim that a live channel currently assigns them to RPM.
            static const uint32_t items[] = {13u, 266u, 18u, 342u};
            for (unsigned i = 0; i < sizeof(items) / sizeof(items[0]); ++i) {
                PbamSmem11::Span span{};
                const auto rc = PbamSmem11::lookup(snapshot->view(), resources.regions, 2u, items[i], span);
                snprintf(line, sizeof(line), "[SMEM] item=%u rc=%u region=%u offset=0x%x bytes=0x%x pa=0x%llx\n",
                         items[i], static_cast<unsigned>(rc), static_cast<unsigned>(span.region),
                         span.offset, span.bytes, static_cast<unsigned long long>(span.physical));
                pbam_usb_puts(line);
            }
        }
    }
    snapshot->~Snapshot(); IOFree(allocation, sizeof(Snapshot));
}

// Explicit bounded channel metadata only. No FIFO payload, takeover or power I/O.
static void emit_smd_metadata(void) {
    PbamSmemDeviceTree dt;
    PbamSmemResources::Config resources;
    if (!PbamSmemResources::load(dt, resources)) {
        pbam_usb_puts("[SMD] resource_contract=missing_or_mismatched ownership=unproven transport=unverified\n");
        return;
    }
    using Capture = PbamSmem11Xnu;
    using Scratch = Capture::DiscoveryScratch;
    void *allocation = IOMallocZero(sizeof(Scratch));
    if (!allocation) {
        pbam_usb_puts("[SMD] scratch_allocation=failed ownership=unproven transport=unverified\n");
        return;
    }
    Scratch *scratch = new (allocation) Scratch;
    IOReturn mapResult = kIOReturnNotReady;
    Capture *capture = shared_smem_capture(resources, mapResult);
    char line[224];
    if (!capture || mapResult != kIOReturnSuccess) {
        emit_smem_mapping_failure("SMD", mapResult, capture);
    } else {
        Capture::Discovery metadata;
        const auto result = capture->discoverRpm(*scratch, metadata);
        using R = Capture::DiscoveryResult;
        const char *name = "not_ready";
        switch (result) {
        case R::Ok: name = "repeatable_observation"; break;
        case R::CaptureFailed: name = "allocator_capture_failed"; break;
        case R::InvalidAllocation: name = "invalid_allocation"; break;
        case R::NotFound: name = "rpm_not_found"; break;
        case R::InvalidChannel: name = "invalid_channel"; break;
        case R::MappingFailed: name = "mapping_failed_retry_after_reboot"; break;
        case R::Changing: name = "metadata_changing"; break;
        case R::InvalidInfo: name = "invalid_info"; break;
        default: break;
        }
        snprintf(line, sizeof(line), "[SMD] metadata=%s fifo_access=0 notify=0 ownership=unproven transport=unverified\n", name);
        pbam_usb_puts(line);
        if (result == R::Ok) {
            const auto &c = metadata.channel;
            snprintf(line, sizeof(line), "[SMD] table=%u slot=%u cid=%u info_item=%u fifo_item=%u word_flags=%u fifo_half=%u\n",
                     c.tableItem, c.slot, c.cid, c.infoItem, c.fifoItem,
                     c.wordFlags ? 1u : 0u, c.fifoBytesPerDirection);
            pbam_usb_puts(line);
            const Capture::Direction *dirs[] = {&metadata.tx, &metadata.rx};
            for (unsigned i = 0; i < 2u; ++i) {
                const auto &v = *dirs[i];
                snprintf(line, sizeof(line), "[SMD] direction=%s state=%u flags=0x%x tail=%u head=%u inherited_state_not_ownership=1\n",
                         i ? "rx" : "tx", v.state, v.flags, v.tail, v.head);
                pbam_usb_puts(line);
            }
        }
    }
    scratch->~Scratch(); IOFree(allocation, sizeof(Scratch));
}

// Read the GCC graphics page only. GPU and SMMU register
// accesses need separately established power, clocks and ownership; this command
// does not enable them, authenticate ZAP, or submit work.
static void emit_gpu_power(void) {
    // PBAM00 live DT: qcom,gcc-gfx-sdm450 at 0x01800000/0x80000.
    // Offsets: msm-clocks-hwio-8953.h; GDSCs: msm-gdsc-8916.dtsi.
    // The USB GCC mapping ends at +0x50000, so +0x59000 needs its own page.
    static vm_offset_t gfx = 0;
    if (!gfx) gfx = ml_io_map(0x01859000u, 0x1000u);
    if (!gfx) {
        pbam_usb_puts("[GPU-PWR] GCC graphics mapping failed; execution=unverified\n");
        return;
    }
    static const struct { const char *name; uint32_t offset; } registers[] = {
        {"gx_gdsc", 0x01cu}, {"cx_gdsc", 0x04cu},
        {"core_cbcr", 0x020u}, {"iface_cbcr", 0x028u},
        {"mem_iface_cbcr", 0x034u}, {"alt_mem_iface_cbcr", 0x030u},
        {"timer_cbcr", 0x040u}, {"aon_cbcr", 0x044u},
        {"root_cmd", 0x000u}, {"root_cfg", 0x004u},
    };
    pbam_usb_puts("[GPU-PWR] sdm450 gcc=0x01859000 read_only=1 execution=unverified\n");
    char line[112];
    for (unsigned i = 0; i < sizeof(registers) / sizeof(registers[0]); ++i) {
        const uint32_t value = rd32(gfx, registers[i].offset);
        snprintf(line, sizeof(line), "[GPU-PWR] %s off=0x%03x raw=0x%08x\n",
                 registers[i].name, registers[i].offset, value);
        pbam_usb_puts(line);
    }
}

static void emit_dslot(void) {
    uint64_t base = pbam_dslot_buf[3] ? pbam_dslot_buf[3] : pbam_dslot_buf[0];
    if (!base) {
        pbam_usb_puts("[DSLOT] base=0\n");
        return;
    }
    char hdr[64];
    snprintf(hdr, sizeof(hdr), "[DSLOT] base=0x%llx\n", (unsigned long long)base);
    pbam_usb_puts(hdr);
    for (int i = 0; i < 9; i++) {
        char buf[80];
        const volatile uint8_t *src = (const volatile uint8_t *)(uintptr_t)(base + (uint64_t)(i * 80));
        for (int k = 0; k < 78; k++) {
            uint8_t ch = src[k];
            buf[k] = (ch >= 0x20u && ch <= 0x7eu) ? (char)ch : ' ';
        }
        buf[78] = 0;
        int end = 77;
        while (end >= 0 && buf[end] == ' ') buf[end--] = 0;
        if (buf[0]) {
            char line[96];
            snprintf(line, sizeof(line), "L%d: %s\n", i, buf);
            pbam_usb_puts(line);
        }
    }
}

static void handle_cmd(char *cmd) {
    char *tok[6] = {nullptr};
    int nt = 0;
    char *p = cmd;
    while (*p && nt < 6) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        tok[nt++] = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        if (*p) *p++ = 0;
    }
    if (!nt) return;
    g_flush_fast = 1;

    if (str_eq(tok[0], "help") || str_eq(tok[0], "?")) {
        pbam_usb_puts(
            "PBAM00 R/W Debug Console:\n"
            "  s                     - status + uptime\n"
            "  dslot                 - dump 9 live ramoops lines\n"
            "  hid                   - deep IOHID dev/iface/drv/elements dump\n"
            "  fb                    - report swap/blit, VBL and IPC counters only\n"
            "  gpu                   - read GCC graphics power/clock state only\n"
            "  gpu stage             - load pinned disk microcode and prepare CPU-owned DMA\n"
            "  gpu smem              - bounded allocator-header metadata under S:3 (no channel/FIFO access)\n"
            "  gpu smd               - repeated RPM channel metadata samples (no FIFO/reset/notify)\n"
            "  gpu fw <op>           - begin pm4|pfp / data hex_offset hex_bytes / commit / abort / status\n"
            "  tap [x y]             - inject touch tap (default 360 760)\n"
            "  swipe [x0 y0 x1 y1]   - inject 20-step touch swipe (default 360 1500 360 600)\n"
            "  tune [hex]            - get/set pbam_hid_tune (0x17 default, +0x20 evlog)\n"
            "  r64 <hex_va> [cnt]    - safe read 64-bit kernel words (max 32)\n"
            "  r32 <hex_va> [cnt]    - safe read 32-bit kernel words (max 64)\n"
            "  w32 <hex_va> <hex_v>  - write 32-bit kernel VA (>=0xffffff8000000000)\n"
            "  w64 <hex_va> <hex_v>  - write 64-bit kernel VA (>=0xffffff8000000000)\n"
            "  mmio <hex_pa> [cnt]   - read 32-bit physical MMIO regs (max 16)\n"
            "  hb                    - toggle 5s auto heartbeat\n"
            "  t                     - toggle live touch trace\n"
            "  REBOOT                - reset to Recovery via APSS WDT0\n");
    } else if (str_eq(tok[0], "s")) {
        emit_status("STAT");
    } else if (str_eq(tok[0], "h")) {
        emit_status("HID");
    } else if (str_eq(tok[0], "dslot")) {
        emit_dslot();
    } else if (str_eq(tok[0], "hid")) {
        pbam_hid_debug_dump();
    } else if (str_eq(tok[0], "fb")) {
        emit_fb();
    } else if (str_eq(tok[0], "gpu")) {
        if (nt == 1) emit_gpu_power();
        else if (nt == 2 && str_eq(tok[1], "stage")) stage_gpu_memory();
        else if (nt == 2 && str_eq(tok[1], "smem")) emit_smem_metadata();
        else if (nt == 2 && str_eq(tok[1], "smd")) emit_smd_metadata();
        else if (nt >= 2 && str_eq(tok[1], "fw")) handle_gpu_firmware(tok, nt);
        else pbam_usb_puts("[ERR] usage: gpu [stage|smem|smd|fw <op>]\n");
    } else if (str_eq(tok[0], "tap")) {
        uint32_t x = 360u, y = 760u;
        if (nt >= 3) {
            (void)parse_u32_dec(tok[1], &x);
            (void)parse_u32_dec(tok[2], &y);
        }
        pbam_hid_inject_tap(x, y);
    } else if (str_eq(tok[0], "swipe")) {
        uint32_t x0 = 360u, y0 = 1500u, x1 = 360u, y1 = 600u;
        if (nt >= 5) {
            (void)parse_u32_dec(tok[1], &x0);
            (void)parse_u32_dec(tok[2], &y0);
            (void)parse_u32_dec(tok[3], &x1);
            (void)parse_u32_dec(tok[4], &y1);
        }
        pbam_hid_inject_swipe(x0, y0, x1, y1);
    } else if (str_eq(tok[0], "tune")) {
        char ln[80];
        if (nt >= 2) {
            uint64_t val = 0;
            if (!parse_u64_hex(tok[1], &val)) {
                pbam_usb_puts("[ERR] bad hex\n");
            } else {
                pbam_hid_tune = (uint32_t)val;
                snprintf(ln, sizeof(ln), "[TUNE] set 0x%x\n", pbam_hid_tune);
                pbam_usb_puts(ln);
            }
        } else {
            snprintf(ln, sizeof(ln), "[TUNE] 0x%x edge_err=%u\n", pbam_hid_tune, pbam_edge_err);
            pbam_usb_puts(ln);
        }
    } else if (str_eq(tok[0], "r64") && nt >= 2) {
        uint64_t va = 0;
        uint32_t cnt = 4u;
        if (!parse_u64_hex(tok[1], &va)) {
            pbam_usb_puts("[ERR] bad addr\n");
        } else {
            if (nt >= 3) (void)parse_u32_dec(tok[2], &cnt);
            if (cnt == 0u) cnt = 1u;
            if (cnt > 32u) cnt = 32u;
            va &= ~7ULL;
            for (uint32_t i = 0; i < cnt; i++) {
                uint64_t w = 0;
                char ln[80];
                if (ml_nofault_copy((vm_offset_t)(va + i * 8u), (vm_offset_t)&w, 8) == 8) {
                    snprintf(ln, sizeof(ln), "0x%016llx: 0x%016llx\n",
                        (unsigned long long)(va + i * 8u), (unsigned long long)w);
                } else {
                    snprintf(ln, sizeof(ln), "0x%016llx: <fault>\n",
                        (unsigned long long)(va + i * 8u));
                }
                pbam_usb_puts(ln);
            }
        }
    } else if (str_eq(tok[0], "r32") && nt >= 2) {
        uint64_t va = 0;
        uint32_t cnt = 8u;
        if (!parse_u64_hex(tok[1], &va)) {
            pbam_usb_puts("[ERR] bad addr\n");
        } else {
            if (nt >= 3) (void)parse_u32_dec(tok[2], &cnt);
            if (cnt == 0u) cnt = 1u;
            if (cnt > 64u) cnt = 64u;
            va &= ~3ULL;
            for (uint32_t i = 0; i < cnt; i++) {
                uint32_t w = 0;
                char ln[64];
                if (ml_nofault_copy((vm_offset_t)(va + i * 4u), (vm_offset_t)&w, 4) == 4) {
                    snprintf(ln, sizeof(ln), "0x%016llx: 0x%08x\n",
                        (unsigned long long)(va + i * 4u), w);
                } else {
                    snprintf(ln, sizeof(ln), "0x%016llx: <fault>\n",
                        (unsigned long long)(va + i * 4u));
                }
                pbam_usb_puts(ln);
            }
        }
    } else if (str_eq(tok[0], "w32") && nt >= 3) {
        uint64_t va = 0, val = 0;
        if (!parse_u64_hex(tok[1], &va) || !parse_u64_hex(tok[2], &val) ||
            va < 0xffffff8000000000ULL || (va & 3ULL)) {
            pbam_usb_puts("[ERR] need aligned kernel VA >= 0xffffff8000000000\n");
        } else {
            uint32_t v32 = (uint32_t)val;
            *(volatile uint32_t *)(uintptr_t)va = v32;
            __asm__ volatile("dsb sy" ::: "memory");
            char ln[80];
            snprintf(ln, sizeof(ln), "[W32] 0x%016llx = 0x%08x\n", (unsigned long long)va, v32);
            pbam_usb_puts(ln);
        }
    } else if (str_eq(tok[0], "w64") && nt >= 3) {
        uint64_t va = 0, val = 0;
        if (!parse_u64_hex(tok[1], &va) || !parse_u64_hex(tok[2], &val) ||
            va < 0xffffff8000000000ULL || (va & 7ULL)) {
            pbam_usb_puts("[ERR] need aligned kernel VA >= 0xffffff8000000000\n");
        } else {
            *(volatile uint64_t *)(uintptr_t)va = val;
            __asm__ volatile("dsb sy" ::: "memory");
            char ln[96];
            snprintf(ln, sizeof(ln), "[W64] 0x%016llx = 0x%016llx\n",
                (unsigned long long)va, (unsigned long long)val);
            pbam_usb_puts(ln);
        }
    } else if (str_eq(tok[0], "mmio") && nt >= 2) {
        uint64_t pa = 0;
        uint32_t cnt = 4u;
        if (!parse_u64_hex(tok[1], &pa)) {
            pbam_usb_puts("[ERR] bad phys addr\n");
        } else {
            if (nt >= 3) (void)parse_u32_dec(tok[2], &cnt);
            if (cnt == 0u) cnt = 1u;
            if (cnt > 16u) cnt = 16u;
            pa &= ~3ULL;
            vm_offset_t pg = (vm_offset_t)(pa & ~0xfffULL);
            if (pg != g_mmio_cache_pa || !g_mmio_cache_va) {
                vm_offset_t mapped = ml_io_map(pg, 0x1000u);
                if (!mapped) {
                    pbam_usb_puts("[ERR] ml_io_map failed\n");
                    return;
                }
                g_mmio_cache_pa = pg;
                g_mmio_cache_va = mapped;
            }
            for (uint32_t i = 0; i < cnt; i++) {
                uint64_t cur = pa + i * 4u;
                if ((cur & ~0xfffULL) != pg) break;
                uint32_t v = rd32(g_mmio_cache_va, (uint32_t)(cur & 0xfffu));
                char ln[64];
                snprintf(ln, sizeof(ln), "PA 0x%08llx: 0x%08x\n", (unsigned long long)cur, v);
                pbam_usb_puts(ln);
            }
        }
    } else if (str_eq(tok[0], "hb")) {
        g_hb_enabled = g_hb_enabled ? 0u : 1u;
        pbam_usb_puts(g_hb_enabled ? "[HB] ON (5s)\n" : "[HB] OFF\n");
    } else if (str_eq(tok[0], "t")) {
        g_touch_trace = g_touch_trace ? 0u : 1u;
        pbam_usb_puts(g_touch_trace ? "[TOUCH] trace ON\n" : "[TOUCH] trace OFF\n");
    } else if (str_eq(tok[0], "REBOOT")) {
        pbam_usb_puts("[PBAM00] REBOOTING via APSS WDT0...\n");
        pbam_usb_reboot_req = 1u;
    } else {
        pbam_usb_puts("[ERR] unknown cmd (try 'help')\n");
    }
}

static void handle_bulk_out(void) {
    dcache_inval(g_dma_va + DMA_TRB_BULK_OUT, sizeof(Dwc3Trb));
    Dwc3Trb *trb = (Dwc3Trb *)(g_dma_va + DMA_TRB_BULK_OUT);
    uint32_t rem = trb->size & 0x00ffffffu;
    uint32_t got = (rem <= 512u) ? (512u - rem) : 0u;
    g_bulk_out_busy = 0;
    if (got) {
        dcache_inval(g_dma_va + DMA_BUF_BULK_OUT, got);
        for (uint32_t i = 0; i < got; i++) {
            char c = (char)g_dma_va[DMA_BUF_BULK_OUT + i];
            if (c == '\r' || c == '\n') {
                g_cmd_buf[g_cmd_len] = 0;
                handle_cmd(g_cmd_buf);
                g_cmd_len = 0;
            } else if (g_cmd_len < sizeof(g_cmd_buf) - 1u) {
                g_cmd_buf[g_cmd_len++] = c;
            }
        }
    }
    if (g_configured) {
        bulk_arm_out();
    }
}

static void handle_usb_reset(void) {
    dwc3_end_xfer(EP_PHYS_1_IN);
    dwc3_end_xfer(EP_PHYS_2_OUT);
    dwc3_end_xfer(EP_PHYS_2_IN);
    g_configured = 0;
    g_bulk_out_busy = 0;
    g_bulk_in_busy = 0;
    wr32(g_dwc3, DWC3_DALEPENA, 0x3u);
    uint32_t dcfg = rd32(g_dwc3, DWC3_DCFG);
    wr32(g_dwc3, DWC3_DCFG, dcfg & ~(0x7fu << 3));
    ep0_arm_setup();
}

static void handle_connect_done(void) {
    uint32_t spd = rd32(g_dwc3, DWC3_DSTS) & 0x7u;
    g_bulk_mps = (spd == 0u) ? 512u : 64u;
    dwc3_ep_cfg(EP_PHYS_0_OUT, 0u, 64u, 0u, 2u, 0u, true);
    dwc3_ep_cfg(EP_PHYS_0_IN,  0u, 64u, 0u, 2u, 0u, true);
    if (pbam_usb_stage < 6u) pbam_usb_stage = 6u;
}

static void process_events(void) {
    uint32_t cnt = rd32(g_dwc3, DWC3_GEVNTCOUNT0) & 0xffffu;
    if (!cnt) return;
    dcache_inval(g_dma_va + DMA_EVT_OFF, DMA_EVT_SIZE);
    uint32_t processed = 0;
    while (processed + 4u <= cnt) {
        uint32_t ev = *(volatile uint32_t *)(g_dma_va + DMA_EVT_OFF + g_evt_pos);
        g_evt_pos = (g_evt_pos + 4u) & (DMA_EVT_SIZE - 1u);
        processed += 4u;
        pbam_usb_ev = pbam_usb_ev + 1u;

        if ((ev & 1u) != 0u) {
            if (((ev >> 1) & 0x7fu) == 0u) {
                uint32_t devt = (ev >> 8) & 0x0fu;
                if (devt == 0u) {
                    g_configured = 0;
                    g_bulk_out_busy = 0;
                    g_bulk_in_busy = 0;
                } else if (devt == 1u) {
                    handle_usb_reset();
                } else if (devt == 2u) {
                    handle_connect_done();
                }
            }
        } else {
            uint32_t ep = (ev >> 1) & 0x1fu;
            uint32_t type = (ev >> 6) & 0x0fu;
            if (ep == EP_PHYS_0_OUT || ep == EP_PHYS_0_IN) {
                if (type == 1u) {
                    g_ep_rsc[ep] = 0xffu;
                    if (g_ep0_state == EP0_SETUP && ep == EP_PHYS_0_OUT) {
                        handle_setup();
                    } else if (g_ep0_state == EP0_DATA_IN && ep == EP_PHYS_0_IN) {
                        ep0_queue_status(false, true);
                    } else if (g_ep0_state == EP0_DATA_OUT && ep == EP_PHYS_0_OUT) {
                        if (g_ep0_pending_req == 0x20u) {
                            dcache_inval(g_dma_va + DMA_BUF_EP0, 64);
                            bcopy_local(g_line_coding, g_dma_va + DMA_BUF_EP0, 7);
                            g_ep0_pending_req = 0;
                        }
                        ep0_queue_status(true, true);
                    } else if (g_ep0_state == EP0_STATUS_IN || g_ep0_state == EP0_STATUS_OUT) {
                        ep0_arm_setup();
                    }
                } else if (type == 3u) {
                    uint32_t st = (ev >> 12) & 0x0fu;
                    if (st == 2u && !g_ep0_status_queued) {
                        if (g_ep0_state == EP0_DATA_IN) ep0_queue_status(false, true);
                        else if (g_ep0_state == EP0_DATA_OUT) ep0_queue_status(true, true);
                    }
                }
            } else if (ep == EP_PHYS_2_OUT && type == 1u) {
                g_ep_rsc[ep] = 0xffu;
                handle_bulk_out();
            } else if (ep == EP_PHYS_2_IN && type == 1u) {
                g_ep_rsc[ep] = 0xffu;
                g_bulk_in_busy = 0;
            }
        }
    }
    wr32(g_dwc3, DWC3_GEVNTCOUNT0, processed);
}

static void rcg_update(uint32_t cmd_off, uint32_t cfg_off, uint32_t cfg_val) {
    wr32(g_gcc, cfg_off, cfg_val);
    wr32(g_gcc, cmd_off, rd32(g_gcc, cmd_off) | 1u);
    for (int i = 0; i < 1000; i++) {
        if ((rd32(g_gcc, cmd_off) & 1u) == 0u) break;
        udelay(1);
    }
}

static void bcr_pulse(uint32_t off, uint32_t us) {
    wr32(g_gcc, off, 1u);
    udelay(us);
    wr32(g_gcc, off, 0u);
    udelay(us);
}

static void cbcr_enable(uint32_t off) {
    wr32(g_gcc, off, rd32(g_gcc, off) | 1u);
    for (int i = 0; i < 1000; i++) {
        if ((rd32(g_gcc, off) & (1u << 31)) == 0u) break;
        udelay(1);
    }
}

static bool usb_hw_bringup(void) {
    g_gcc = ml_io_map(GCC_PHYS, GCC_SIZE);
    g_qusb = ml_io_map(QUSB_PHYS, QUSB_SIZE);
    g_ahb2phy = ml_io_map(AHB2PHY_PHYS, AHB2PHY_SIZE);
    g_dwc3 = ml_io_map(DWC3_PHYS, DWC3_SIZE);
    if (!g_gcc || !g_qusb || !g_ahb2phy || !g_dwc3) return false;
    g_qscratch = g_dwc3 + QSCRATCH_OFF;

    pbam_usb_stage = 1u;
    wr32(g_gcc, GCC_USB30_GDSCR, rd32(g_gcc, GCC_USB30_GDSCR) & ~1u);
    for (int i = 0; i < 5000; i++) {
        if (rd32(g_gcc, GCC_USB30_GDSCR) & (1u << 31)) break;
        udelay(1);
    }
    rcg_update(GCC_USB30_MASTER_CMD_RCGR, GCC_USB30_MASTER_CFG_RCGR, 0x10bu);
    rcg_update(GCC_USB30_MOCK_CMD_RCGR, GCC_USB30_MOCK_CFG_RCGR, 0x0u);
    rcg_update(GCC_USB30_AUX_CMD_RCGR, GCC_USB30_AUX_CFG_RCGR, 0x0u);
    cbcr_enable(GCC_USB_PHY_CFG_AHB_CBCR);
    cbcr_enable(GCC_SYS_NOC_USB3_AXI_CBCR);
    cbcr_enable(GCC_USB30_MASTER_CBCR);
    cbcr_enable(GCC_USB30_SLEEP_CBCR);
    cbcr_enable(GCC_USB30_MOCK_UTMI_CBCR);
    cbcr_enable(GCC_USB30_AUX_CBCR);
    wr32(g_gcc, GCC_QUSB2_PHY_REF_CLK, rd32(g_gcc, GCC_QUSB2_PHY_REF_CLK) | 1u);

    pbam_usb_stage = 2u;
    bcr_pulse(GCC_USB30_BCR, 50u);
    bcr_pulse(GCC_QUSB2_PHY_BCR, 100u);
    wr32(g_ahb2phy, 0x10u, 0x11u);
    wr32(g_qusb, 0xb4u, 0x23u);
    static const struct { uint32_t off; uint32_t val; } kQusbSeq[] = {
        { 0x80u, 0x78u }, { 0x84u, 0xb3u }, { 0x88u, 0x83u }, { 0x8cu, 0xc7u },
        { 0x9cu, 0x14u }, { 0x08u, 0x30u }, { 0x0cu, 0x79u }, { 0x10u, 0x21u },
        { 0x90u, 0x00u }, { 0x1cu, 0x9fu }, { 0x18u, 0x00u },
    };
    for (unsigned i = 0; i < sizeof(kQusbSeq) / sizeof(kQusbSeq[0]); i++) {
        wr32(g_qusb, kQusbSeq[i].off, kQusbSeq[i].val);
    }
    wr32(g_qusb, 0xb4u, 0x22u);
    udelay(200u);
    for (int i = 0; i < 100; i++) {
        if (rd32(g_qusb, 0x38u) & 0x20u) break;
        udelay(5u);
    }

    pbam_usb_stage = 3u;
    wr32(g_qscratch, QSCRATCH_GEN_CFG, rd32(g_qscratch, QSCRATCH_GEN_CFG) & ~(1u << 1));
    wr32(g_qscratch, QSCRATCH_RAM1, 0u);
    wr32(g_qscratch, QSCRATCH_GEN_CFG, rd32(g_qscratch, QSCRATCH_GEN_CFG) | (1u << 8));
    udelay(1u);
    wr32(g_qscratch, QSCRATCH_GEN_CFG, rd32(g_qscratch, QSCRATCH_GEN_CFG) | (1u << 0) | (1u << 3));
    udelay(1u);
    wr32(g_qscratch, QSCRATCH_GEN_CFG, rd32(g_qscratch, QSCRATCH_GEN_CFG) & ~(1u << 8));
    wr32(g_qscratch, QSCRATCH_HS_COMMON, rd32(g_qscratch, QSCRATCH_HS_COMMON) | (1u << 12));
    wr32(g_qscratch, QSCRATCH_HS_CTRL, rd32(g_qscratch, QSCRATCH_HS_CTRL) |
        (1u << 13) | (1u << 20) | (1u << 21) | (1u << 22) | (1u << 23) | (1u << 28));

    pbam_usb_stage = 4u;
    pbam_usb_id = rd32(g_dwc3, DWC3_GSNPSID);

    wr32(g_dwc3, DWC3_DCTL, rd32(g_dwc3, DWC3_DCTL) & ~(1u << 31));
    for (int i = 0; i < 500; i++) {
        if (rd32(g_dwc3, DWC3_DSTS) & (1u << 22)) break;
        udelay(100u);
    }

    wr32(g_dwc3, DWC3_GCTL, rd32(g_dwc3, DWC3_GCTL) | (1u << 11));
    wr32(g_dwc3, DWC3_GUSB2PHYCFG0, rd32(g_dwc3, DWC3_GUSB2PHYCFG0) | (1u << 31));
    wr32(g_dwc3, DWC3_GUSB3PIPECTL0, rd32(g_dwc3, DWC3_GUSB3PIPECTL0) | (1u << 31));
    IOSleep(10);
    wr32(g_dwc3, DWC3_GUSB2PHYCFG0, rd32(g_dwc3, DWC3_GUSB2PHYCFG0) & ~(1u << 31));
    wr32(g_dwc3, DWC3_GUSB3PIPECTL0, rd32(g_dwc3, DWC3_GUSB3PIPECTL0) & ~(1u << 31));
    IOSleep(10);
    wr32(g_dwc3, DWC3_GCTL, rd32(g_dwc3, DWC3_GCTL) & ~(1u << 11));

    wr32(g_dwc3, DWC3_DCTL, rd32(g_dwc3, DWC3_DCTL) | (1u << 30));
    for (int i = 0; i < 1000; i++) {
        if ((rd32(g_dwc3, DWC3_DCTL) & (1u << 30)) == 0u) break;
        udelay(100u);
    }

    wr32(g_dwc3, DWC3_GSBUSCFG0, 0x0eu);
    uint32_t gctl = rd32(g_dwc3, DWC3_GCTL);
    gctl = (gctl & ~(3u << 12)) | (2u << 12);
    wr32(g_dwc3, DWC3_GCTL, gctl);

    uint32_t phy2 = rd32(g_dwc3, DWC3_GUSB2PHYCFG0);
    phy2 &= ~((1u << 6) | (1u << 3) | (0xfu << 10));
    phy2 |= (9u << 10);
    wr32(g_dwc3, DWC3_GUSB2PHYCFG0, phy2);

    g_dma_md = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task,
        kIODirectionInOut | kIOMemoryPhysicallyContiguous | kIOMemoryMapperNone,
        DMA_SIZE,
        0xFFFFFFFFULL);
    if (!g_dma_md) return false;
    IOByteCount seg_len = 0;
    addr64_t pa = g_dma_md->getPhysicalSegment(0, &seg_len, kIOMemoryMapperNone);
    if (!pa || pa > 0xFFFFFFFFULL || seg_len < DMA_SIZE) return false;
    g_dma_va = (uint8_t *)g_dma_md->getBytesNoCopy();
    g_dma_pa = (uint32_t)pa;
    for (uint32_t i = 0; i < DMA_SIZE; i++) g_dma_va[i] = 0;
    dcache_clean(g_dma_va, DMA_SIZE);

    g_evt_pos = 0;
    wr32(g_dwc3, DWC3_GEVNTADRLO0, g_dma_pa + DMA_EVT_OFF);
    wr32(g_dwc3, DWC3_GEVNTADRHI0, 0u);
    wr32(g_dwc3, DWC3_GEVNTSIZ0, DMA_EVT_SIZE | (1u << 31));
    wr32(g_dwc3, DWC3_GEVNTCOUNT0, 0u);

    wr32(g_dwc3, DWC3_DCFG, (4u << 17));
    wr32(g_dwc3, DWC3_DEVTEN, 0x07u);

    (void)dwc3_ep_cmd(EP_PHYS_0_OUT, DEPCMD_DEPSTARTCFG, 0, 0, 0);
    dwc3_ep_cfg(EP_PHYS_0_OUT, 0u, 64u, 0u, 0u, 0u, true);
    dwc3_ep_cfg(EP_PHYS_0_IN,  0u, 64u, 0u, 0u, 0u, true);
    wr32(g_dwc3, DWC3_DALEPENA, 0x3u);

    ep0_arm_setup();
    wr32(g_dwc3, DWC3_DCTL, rd32(g_dwc3, DWC3_DCTL) | (1u << 31));
    pbam_usb_stage = 5u;
    return true;
}

static void pbam_usb_thread(void *ctx __unused, wait_result_t wr __unused) {
    IOSleep(200);
    if (!usb_hw_bringup()) return;
    uint64_t last_hb = now_ms();
    uint32_t last_ev = pbam_touch_ev;
    for (;;) {
        process_events();
        bulk_try_tx();
        if (g_flush_fast) {
            uint64_t deadline = now_ms() + 200u;
            while (g_tx.available() > 0u && now_ms() < deadline) {
                process_events();
                bulk_try_tx();
                udelay(100u);
            }
            g_flush_fast = 0;
        }
        uint64_t t = now_ms();
        if (g_configured) {
            if (g_touch_trace && pbam_touch_ev != last_ev) {
                last_ev = pbam_touch_ev;
                emit_status("T");
            }
            if (g_hb_enabled && (uint32_t)(t - last_hb) >= 5000u) {
                last_hb = t;
                emit_status("PBAM00");
            }
        }
        IOSleep(2);
    }
}

extern "C" void pbam_start_usb_serial(void) {
    if (g_usb_started) return;
    g_usb_started = 1;
    thread_t th = THREAD_NULL;
    if (kernel_thread_start(pbam_usb_thread, nullptr, &th) == KERN_SUCCESS) {
        thread_deallocate(th);
    }
}
