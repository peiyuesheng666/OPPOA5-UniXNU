// PBAM00 (SDM450) BLSP1 QUP3 I2C + TLMM GPIO open-drain fallback
// for Samsung sec-s6d7at0 touchscreen @ 0x48 (IRQ GPIO 65, SDA 10, SCL 11).

#include <IOKit/IOLib.h>
#include <kern/thread.h>
#include <stdint.h>
#include <stddef.h>

extern "C" vm_offset_t ml_io_map(vm_offset_t phys_addr, vm_size_t size);
extern "C" int snprintf(char *str, size_t size, const char *format, ...);
extern "C" volatile uint64_t pbam_dslot_buf[32];
extern "C" int pbam_touch_hid_start(void);
extern "C" void pbam_touch_hid_emit(const uint8_t *report61);
extern "C" volatile uint32_t pbam_hid_ready;
extern "C" volatile uint32_t pbam_hid_drv;
extern "C" volatile uint32_t pbam_hid_reports;
extern "C" volatile uint32_t pbam_hid_disp;
extern "C" volatile uint32_t pbam_hid_edge;
extern "C" volatile uint32_t pbam_hid_flags;
extern "C" volatile uint32_t pbam_hid_rcnt;
extern "C" volatile uint32_t pbam_hid_err;
extern "C" volatile uint32_t pbam_usb_stage;
extern "C" volatile uint32_t pbam_usb_id;
extern "C" volatile uint32_t pbam_usb_ev;

struct PbamFingerSlot {
    uint8_t active;
    uint8_t release_pending;
    uint16_t x;
    uint16_t y;
};
static PbamFingerSlot g_fingers[10];

extern "C" volatile uint32_t pbam_touch_mode = 0;
extern "C" volatile uint32_t pbam_touch_id = 0;
extern "C" volatile uint32_t pbam_touch_bs = 0;
extern "C" volatile uint32_t pbam_touch_ev = 0;
extern "C" volatile uint32_t pbam_touch_coords = 0;
extern "C" volatile uint32_t pbam_touch_seq = 0;
extern "C" volatile uint32_t pbam_touch_x = 0;
extern "C" volatile uint32_t pbam_touch_y = 0;
extern "C" volatile uint32_t pbam_touch_st = 0;
extern "C" volatile uint32_t pbam_touch_tid = 0;

static volatile uint32_t g_pbam_touch_fw = 0;
static volatile uint32_t g_pbam_touch_raw = 0;
static volatile uint32_t g_pbam_touch_g65 = 1;
static volatile int g_pbam_touch_started = 0;

static vm_offset_t g_gcc_va = 0;
static vm_offset_t g_tlmm_va = 0;
static vm_offset_t g_qup_va = 0;

static constexpr uint32_t SEC_ADDR = 0x48u;

static constexpr uint32_t GCC_PHYS = 0x01800000u;
static constexpr uint32_t GCC_SIZE = 0x50000u;
static constexpr uint32_t GCC_APCS_VOTE = 0x45004u;
static constexpr uint32_t GCC_BLSP1_AHB_CBCR = 0x01008u;
static constexpr uint32_t GCC_BLSP1_QUP3_CMD_RCGR = 0x04000u;
static constexpr uint32_t GCC_BLSP1_QUP3_CFG_RCGR = 0x04004u;
static constexpr uint32_t GCC_BLSP1_QUP3_CBCR = 0x04020u;

static constexpr uint32_t TLMM_PHYS = 0x01000000u;
static constexpr uint32_t TLMM_SIZE = 0x45000u;
static constexpr uint32_t GPIO10_CFG = 0x0a000u;
static constexpr uint32_t GPIO10_IO  = 0x0a004u;
static constexpr uint32_t GPIO11_CFG = 0x0b000u;
static constexpr uint32_t GPIO11_IO  = 0x0b004u;
static constexpr uint32_t GPIO65_CFG = 0x41000u;
static constexpr uint32_t GPIO65_IO  = 0x41004u;

static constexpr uint32_t QUP_PHYS = 0x078b7000u;
static constexpr uint32_t QUP_SIZE = 0x1000u;
static constexpr uint32_t QUP_CONFIG = 0x000u;
static constexpr uint32_t QUP_STATE = 0x004u;
static constexpr uint32_t QUP_IO_MODES = 0x008u;
static constexpr uint32_t QUP_SW_RESET = 0x00cu;
static constexpr uint32_t QUP_OPERATIONAL = 0x018u;
static constexpr uint32_t QUP_ERROR_FLAGS = 0x01cu;
static constexpr uint32_t QUP_OUT_FIFO_BASE = 0x110u;
static constexpr uint32_t QUP_MX_WRITE_CNT = 0x150u;
static constexpr uint32_t QUP_MX_READ_CNT = 0x208u;
static constexpr uint32_t QUP_IN_FIFO_BASE = 0x218u;
static constexpr uint32_t QUP_I2C_CLK_CTL = 0x400u;
static constexpr uint32_t QUP_I2C_STATUS = 0x404u;
static constexpr uint32_t QUP_I2C_MASTER_CFG = 0x408u;

static constexpr uint32_t QUP_STATE_RESET = 0u;
static constexpr uint32_t QUP_STATE_RUN   = 1u;
static constexpr uint32_t QUP_STATE_PAUSE = 2u;
static constexpr uint32_t QUP_STATE_VALID = (1u << 2);

static constexpr uint32_t QUP_OP_OUT_EMPTY = (1u << 4);
static constexpr uint32_t QUP_OP_OUT_FULL  = (1u << 6);
static constexpr uint32_t QUP_OP_IN_NOT_EMPTY = (1u << 5);
static constexpr uint32_t QUP_OP_MAX_OUTPUT_DONE = (1u << 8);
static constexpr uint32_t QUP_OP_MAX_INPUT_DONE  = (1u << 9);

static constexpr uint8_t TAG_START        = 0x81u;
static constexpr uint8_t TAG_START_STOP   = 0x8bu;
static constexpr uint8_t TAG_DATAWR       = 0x82u;
static constexpr uint8_t TAG_DATAWR_STOP  = 0x83u;
static constexpr uint8_t TAG_DATARD_STOP  = 0x87u;

static inline uint32_t mmio_read32(vm_offset_t base, uint32_t off) {
    return *(volatile uint32_t *)(uintptr_t)(base + off);
}

static inline void mmio_write32(vm_offset_t base, uint32_t off, uint32_t val) {
    *(volatile uint32_t *)(uintptr_t)(base + off) = val;
    __asm__ volatile("dsb sy" ::: "memory");
}

static void pbam_touch_stamp(void) {
    uint64_t base = pbam_dslot_buf[3] ? pbam_dslot_buf[3] : pbam_dslot_buf[0];
    if (!base) {
        return;
    }
    char m = (char)(pbam_touch_mode ? pbam_touch_mode : 'F');
    char buf[79];
    int n = snprintf(buf, sizeof(buf),
        "TPD:%c ev=%u c=%u (%u,%u) f=%u%u/%02x r=%u d=%u U%x/%04x/%u",
        m,
        pbam_touch_ev,
        pbam_touch_coords,
        pbam_touch_x & 0xfffu,
        pbam_touch_y & 0xfffu,
        pbam_hid_ready & 1u,
        pbam_hid_drv & 1u,
        pbam_hid_flags & 0xffu,
        pbam_hid_reports,
        pbam_hid_disp,
        pbam_usb_stage & 0xfu,
        (pbam_usb_id >> 16) & 0xffffu,
        pbam_usb_ev);
    volatile char *o7 = (volatile char *)(uintptr_t)(base + 560);
    for (int k = 0; k < 78; k++) {
        o7[k] = (k < n && buf[k]) ? buf[k] : ' ';
    }
    o7[78] = 0;
    __asm__ volatile("dsb sy" ::: "memory");
}

#if 0 /* v357: verified GPIO open-drain I2C ('G') used directly */
static void pbam_touch_enable_clocks(void) {
    if (!g_gcc_va) {
        return;
    }
    uint32_t vote = mmio_read32(g_gcc_va, GCC_APCS_VOTE);
    mmio_write32(g_gcc_va, GCC_APCS_VOTE, vote | (1u << 10));
    for (int i = 0; i < 2000; i++) {
        if ((mmio_read32(g_gcc_va, GCC_BLSP1_AHB_CBCR) & (1u << 31)) == 0u) {
            break;
        }
        IODelay(1);
    }

    mmio_write32(g_gcc_va, GCC_BLSP1_QUP3_CFG_RCGR, 0u);
    mmio_write32(g_gcc_va, GCC_BLSP1_QUP3_CMD_RCGR, 1u);
    for (int i = 0; i < 2000; i++) {
        if ((mmio_read32(g_gcc_va, GCC_BLSP1_QUP3_CMD_RCGR) & 1u) == 0u) {
            break;
        }
        IODelay(1);
    }

    uint32_t cbcr = mmio_read32(g_gcc_va, GCC_BLSP1_QUP3_CBCR);
    mmio_write32(g_gcc_va, GCC_BLSP1_QUP3_CBCR, cbcr | 1u);
    for (int i = 0; i < 2000; i++) {
        if ((mmio_read32(g_gcc_va, GCC_BLSP1_QUP3_CBCR) & (1u << 31)) == 0u) {
            break;
        }
        IODelay(1);
    }
}

static bool pbam_qup_wait_state(uint32_t st) {
    for (int i = 0; i < 2000; i++) {
        uint32_t cur = mmio_read32(g_qup_va, QUP_STATE);
        if ((cur & QUP_STATE_VALID) && (cur & 3u) == st) {
            return true;
        }
        IODelay(2);
    }
    return false;
}

static bool pbam_qup_set_state(uint32_t st) {
    if (!pbam_qup_wait_state(mmio_read32(g_qup_va, QUP_STATE) & 3u)) {
        return false;
    }
    mmio_write32(g_qup_va, QUP_STATE, st & 3u);
    return pbam_qup_wait_state(st & 3u);
}

static void pbam_qup_init(void) {
    /* Configure GPIO 10 (SDA) / GPIO 11 (SCL) for blsp_i2c3 (func=3, 2mA, no pull) */
    mmio_write32(g_tlmm_va, GPIO10_CFG, 0x0000000cu);
    mmio_write32(g_tlmm_va, GPIO11_CFG, 0x0000000cu);

    mmio_write32(g_qup_va, QUP_SW_RESET, 1u);
    for (int i = 0; i < 500; i++) {
        if ((mmio_read32(g_qup_va, QUP_STATE) & QUP_STATE_VALID) != 0u) {
            break;
        }
        IODelay(2);
    }
    mmio_write32(g_qup_va, QUP_CONFIG, (2u << 8) | 7u);
    mmio_write32(g_qup_va, QUP_IO_MODES, (1u << 16));
    mmio_write32(g_qup_va, QUP_I2C_MASTER_CFG, 1u);
    mmio_write32(g_qup_va, QUP_I2C_CLK_CTL, 0x0000035du); /* 100 kHz @ 19.2 MHz XO */
    mmio_write32(g_qup_va, QUP_ERROR_FLAGS, 0x7fu);
    mmio_write32(g_qup_va, QUP_OPERATIONAL, 0xffffffffu);
    mmio_write32(g_qup_va, QUP_I2C_STATUS, 0xffffffffu);
}

static bool pbam_qup_push_word(uint32_t w) {
    for (int i = 0; i < 2000; i++) {
        if ((mmio_read32(g_qup_va, QUP_OPERATIONAL) & QUP_OP_OUT_FULL) == 0u) {
            mmio_write32(g_qup_va, QUP_OUT_FIFO_BASE, w);
            return true;
        }
        IODelay(2);
    }
    return false;
}

static int pbam_qup_i2c_xfer(uint8_t addr7, const uint8_t *wbuf, uint32_t wlen,
                             uint8_t *rbuf, uint32_t rlen) {
    if (!g_qup_va || wlen > 8u || rlen > 16u || (wlen == 0u && rlen == 0u)) {
        return -1;
    }
    pbam_qup_init();

    uint8_t outb[24];
    uint32_t on = 0;
    if (wlen > 0u) {
        outb[on++] = TAG_START;
        outb[on++] = (uint8_t)(addr7 << 1);
        outb[on++] = (rlen > 0u) ? TAG_DATAWR : TAG_DATAWR_STOP;
        outb[on++] = (uint8_t)wlen;
        for (uint32_t i = 0; i < wlen; i++) {
            outb[on++] = wbuf[i];
        }
    }
    if (rlen > 0u) {
        outb[on++] = TAG_START;
        outb[on++] = (uint8_t)((addr7 << 1) | 1u);
        outb[on++] = TAG_DATARD_STOP;
        outb[on++] = (uint8_t)rlen;
    }
    (void)TAG_START_STOP;

    mmio_write32(g_qup_va, QUP_MX_WRITE_CNT, on);
    mmio_write32(g_qup_va, QUP_MX_READ_CNT, (rlen > 0u) ? (rlen + 2u) : 0u);
    if (!pbam_qup_set_state(QUP_STATE_RUN)) {
        g_pbam_touch_raw = mmio_read32(g_qup_va, QUP_I2C_STATUS);
        return -2;
    }

    for (uint32_t i = 0; i < on; i += 2u) {
        uint32_t lo = outb[i];
        uint32_t hi = (i + 1u < on) ? outb[i + 1u] : 0u;
        if (!pbam_qup_push_word(lo | (hi << 8))) {
            g_pbam_touch_raw = mmio_read32(g_qup_va, QUP_I2C_STATUS);
            return -3;
        }
    }

    uint8_t raw[32];
    uint32_t rn = 0;
    if (rlen > 0u) {
        for (int i = 0; i < 2000 && rn < rlen + 2u; i++) {
            uint32_t op = mmio_read32(g_qup_va, QUP_OPERATIONAL);
            if (op & QUP_OP_IN_NOT_EMPTY) {
                uint32_t w = mmio_read32(g_qup_va, QUP_IN_FIFO_BASE);
                if (rn < sizeof(raw)) raw[rn++] = (uint8_t)(w & 0xffu);
                if (rn < sizeof(raw)) raw[rn++] = (uint8_t)((w >> 8) & 0xffu);
                if (rn < sizeof(raw)) raw[rn++] = (uint8_t)((w >> 16) & 0xffu);
                if (rn < sizeof(raw)) raw[rn++] = (uint8_t)((w >> 24) & 0xffu);
                continue;
            }
            if ((op & QUP_OP_MAX_INPUT_DONE) && rn >= rlen) {
                break;
            }
            uint32_t ist = mmio_read32(g_qup_va, QUP_I2C_STATUS);
            if (ist & 0x00000008u) { /* PACKET_NACKED */
                g_pbam_touch_raw = ist;
                (void)pbam_qup_set_state(QUP_STATE_RESET);
                return -4;
            }
            IODelay(10);
        }
        uint32_t ist = mmio_read32(g_qup_va, QUP_I2C_STATUS);
        g_pbam_touch_raw = ((uint32_t)raw[0] << 24) | ((uint32_t)raw[1] << 16) |
                           ((uint32_t)raw[2] << 8) | (uint32_t)raw[3];
        if (rn >= rlen + 2u && (raw[0] & 0x80u) != 0u) {
            for (uint32_t i = 0; i < rlen; i++) {
                rbuf[i] = raw[2u + i];
            }
        } else if (rn >= rlen) {
            for (uint32_t i = 0; i < rlen; i++) {
                rbuf[i] = raw[i];
            }
        } else {
            g_pbam_touch_raw = ist;
            (void)pbam_qup_set_state(QUP_STATE_RESET);
            return -5;
        }
    } else {
        for (int i = 0; i < 2000; i++) {
            uint32_t op = mmio_read32(g_qup_va, QUP_OPERATIONAL);
            if ((op & QUP_OP_MAX_OUTPUT_DONE) && (op & QUP_OP_OUT_EMPTY)) {
                break;
            }
            IODelay(5);
        }
    }
    (void)pbam_qup_set_state(QUP_STATE_PAUSE);
    (void)pbam_qup_set_state(QUP_STATE_RESET);
    return 0;
}

#endif

/* Open-drain TLMM GPIO 10 (SDA) / GPIO 11 (SCL) bit-bang I2C fallback.
 * Never drives lines HIGH actively — HIGH releases to input with pull-up. */
static inline void bb_sda_high(void) {
    mmio_write32(g_tlmm_va, GPIO10_CFG, 0x00000003u);
}

static inline void bb_sda_low(void) {
    mmio_write32(g_tlmm_va, GPIO10_IO, 0u);
    mmio_write32(g_tlmm_va, GPIO10_CFG, 0x00000200u);
}

static inline void bb_scl_high(void) {
    mmio_write32(g_tlmm_va, GPIO11_CFG, 0x00000003u);
    for (int i = 0; i < 200; i++) {
        if ((mmio_read32(g_tlmm_va, GPIO11_IO) & 1u) != 0u) {
            break;
        }
        IODelay(1);
    }
}

static inline void bb_scl_low(void) {
    mmio_write32(g_tlmm_va, GPIO11_IO, 0u);
    mmio_write32(g_tlmm_va, GPIO11_CFG, 0x00000200u);
}

static inline uint32_t bb_sda_read(void) {
    return mmio_read32(g_tlmm_va, GPIO10_IO) & 1u;
}

static void bb_bus_recover(void) {
    bb_sda_high();
    bb_scl_high();
    IODelay(5);
    for (int i = 0; i < 9; i++) {
        bb_scl_low();
        IODelay(5);
        bb_scl_high();
        IODelay(5);
    }
    bb_sda_low();
    IODelay(5);
    bb_scl_high();
    IODelay(5);
    bb_sda_high();
    IODelay(5);
}

static void bb_start(void) {
    bb_sda_high();
    bb_scl_high();
    IODelay(5);
    bb_sda_low();
    IODelay(5);
    bb_scl_low();
    IODelay(5);
}

static void bb_stop(void) {
    bb_sda_low();
    IODelay(5);
    bb_scl_high();
    IODelay(5);
    bb_sda_high();
    IODelay(5);
}

static bool bb_write_byte(uint8_t b) {
    for (int i = 7; i >= 0; i--) {
        if ((b >> i) & 1u) {
            bb_sda_high();
        } else {
            bb_sda_low();
        }
        IODelay(5);
        bb_scl_high();
        IODelay(5);
        bb_scl_low();
        IODelay(2);
    }
    bb_sda_high();
    IODelay(5);
    bb_scl_high();
    IODelay(5);
    bool ack = (bb_sda_read() == 0u);
    bb_scl_low();
    IODelay(5);
    return ack;
}

static uint8_t bb_read_byte(bool send_ack) {
    uint8_t b = 0;
    bb_sda_high();
    for (int i = 7; i >= 0; i--) {
        IODelay(5);
        bb_scl_high();
        IODelay(5);
        if (bb_sda_read()) {
            b |= (uint8_t)(1u << i);
        }
        bb_scl_low();
    }
    if (send_ack) {
        bb_sda_low();
    } else {
        bb_sda_high();
    }
    IODelay(5);
    bb_scl_high();
    IODelay(5);
    bb_scl_low();
    bb_sda_high();
    IODelay(5);
    return b;
}

static int pbam_gpio_i2c_xfer(uint8_t addr7, const uint8_t *wbuf, uint32_t wlen,
                              uint8_t *rbuf, uint32_t rlen) {
    if (!g_tlmm_va) {
        return -1;
    }
    if (wlen > 0u) {
        bb_start();
        if (!bb_write_byte((uint8_t)(addr7 << 1))) {
            bb_stop();
            return -2;
        }
        for (uint32_t i = 0; i < wlen; i++) {
            if (!bb_write_byte(wbuf[i])) {
                bb_stop();
                return -3;
            }
        }
        if (rlen == 0u) {
            bb_stop();
            return 0;
        }
    }
    if (rlen > 0u) {
        bb_start();
        if (!bb_write_byte((uint8_t)((addr7 << 1) | 1u))) {
            bb_stop();
            return -4;
        }
        for (uint32_t i = 0; i < rlen; i++) {
            rbuf[i] = bb_read_byte(i + 1u < rlen);
        }
        bb_stop();
    }
    return 0;
}

static int pbam_touch_xfer(uint8_t reg, uint8_t *rbuf, uint32_t rlen) {
    uint8_t w = reg;
    return pbam_gpio_i2c_xfer(SEC_ADDR, &w, 1u, rbuf, rlen);
}

static bool pbam_is_sec_id(const uint8_t id[3]) {
    return id[0] == 0xacu && id[1] == 0x7au && id[2] == 0x70u;
}

static void pbam_touch_poll_thread(void *param __unused, wait_result_t wr __unused) {
    uint32_t ticks = 0;
    for (;;) {
        if (pbam_touch_mode != 'Q' && pbam_touch_mode != 'G') {
            IOSleep(500);
            if (g_tlmm_va) {
                g_pbam_touch_g65 = mmio_read32(g_tlmm_va, GPIO65_IO) & 1u;
            }
            pbam_touch_stamp();
            continue;
        }
        IOSleep(20);
        uint32_t g65 = mmio_read32(g_tlmm_va, GPIO65_IO) & 1u;
        g_pbam_touch_g65 = g65;
        bool dirty = false;
        if (g65 == 0u) {
            for (int pkt = 0; pkt < 8; pkt++) {
                uint8_t ev[8] = {0};
                if (pbam_touch_xfer(0x60u, ev, 8u) != 0) {
                    break;
                }
                uint8_t nonzero = 0;
                for (int k = 0; k < 8; k++) {
                    nonzero |= ev[k];
                }
                if (nonzero == 0u) {
                    break;
                }
                pbam_touch_ev = pbam_touch_ev + 1u;
                dirty = true;
                uint32_t eid = ev[0] & 3u;
                if (eid == 0u) {
                    uint32_t tid = (ev[0] >> 2) & 0xfu;
                    uint32_t st  = (ev[0] >> 6) & 3u;
                    uint32_t x   = ((uint32_t)ev[1] << 4) | ((uint32_t)(ev[3] >> 4) & 0xfu);
                    uint32_t y   = ((uint32_t)ev[2] << 4) | ((uint32_t)ev[3] & 0xfu);
                    pbam_touch_tid = tid;
                    pbam_touch_st = st;
                    pbam_touch_x = x;
                    pbam_touch_y = y;
                    pbam_touch_coords = pbam_touch_coords + 1u;
                    pbam_touch_seq = pbam_touch_seq + 1u;
                    g_pbam_touch_raw = ((uint32_t)ev[0] << 24) | ((uint32_t)ev[1] << 16) |
                                       ((uint32_t)ev[2] << 8) | (uint32_t)ev[3];
                    if (tid < 10u) {
                        uint16_t cx = (uint16_t)(x > 719u ? 719u : x);
                        uint16_t cy = (uint16_t)(y > 1519u ? 1519u : y);
                        uint16_t nx = (uint16_t)(((uint32_t)cx * 32767u) / 719u);
                        uint16_t ny = (uint16_t)(((uint32_t)cy * 32767u) / 1519u);
                        if (st == 3u) {
                            g_fingers[tid].active = 0u;
                            g_fingers[tid].release_pending = 1u;
                            g_fingers[tid].x = nx;
                            g_fingers[tid].y = ny;
                        } else {
                            g_fingers[tid].active = 1u;
                            g_fingers[tid].release_pending = 0u;
                            g_fingers[tid].x = nx;
                            g_fingers[tid].y = ny;
                        }
                    }
                }
            }
            if (dirty) {
                uint8_t rpt[61];
                for (int k = 0; k < 61; k++) rpt[k] = 0u;
                uint8_t out_slots = 0u;
                for (uint32_t t = 0; t < 10u && out_slots < 10u; t++) {
                    if (g_fingers[t].active || g_fingers[t].release_pending) {
                        uint32_t off = (uint32_t)out_slots * 6u;
                        if (g_fingers[t].active) {
                            rpt[off] = 0x03u; /* TipSwitch=1 | TouchValid=1 */
                        } else {
                            rpt[off] = 0x02u; /* TipSwitch=0 | TouchValid=1 */
                            g_fingers[t].release_pending = 0u;
                        }
                        rpt[off + 1u] = (uint8_t)(t & 0xffu);
                        rpt[off + 2u] = (uint8_t)(g_fingers[t].x & 0xffu);
                        rpt[off + 3u] = (uint8_t)((g_fingers[t].x >> 8) & 0xffu);
                        rpt[off + 4u] = (uint8_t)(g_fingers[t].y & 0xffu);
                        rpt[off + 5u] = (uint8_t)((g_fingers[t].y >> 8) & 0xffu);
                        out_slots++;
                    }
                }
                rpt[60] = out_slots; /* Total entries including lifting fingers */
                if (out_slots > 0u) {
                    pbam_touch_hid_emit(rpt);
                }
            }
        }
        ticks++;
        if (dirty || (ticks % 25u) == 0u) {
            pbam_touch_stamp();
        }
    }
}

extern "C" void pbam_start_touch_i2c(void) {
    if (g_pbam_touch_started) {
        return;
    }
    g_pbam_touch_started = 1;

    g_gcc_va = ml_io_map(GCC_PHYS, GCC_SIZE);
    g_tlmm_va = ml_io_map(TLMM_PHYS, TLMM_SIZE);
    g_qup_va = ml_io_map(QUP_PHYS, QUP_SIZE);
    if (!g_gcc_va || !g_tlmm_va || !g_qup_va) {
        pbam_touch_mode = 'F';
        pbam_touch_stamp();
        return;
    }

    /* Configure GPIO 65 as input with pull-up (active-low touch IRQ) */
    mmio_write32(g_tlmm_va, GPIO65_CFG, 0x00000003u);
    g_pbam_touch_g65 = mmio_read32(g_tlmm_va, GPIO65_IO) & 1u;

    /* v357: direct GPIO open-drain I2C needs no QUP3 clocks */

    uint8_t id[3] = {0, 0, 0};
    uint8_t reg52 = 0x52u;
    bb_bus_recover();
    int grc = pbam_gpio_i2c_xfer(SEC_ADDR, &reg52, 1u, id, 3u);
    if (grc == 0 && pbam_is_sec_id(id)) {
        pbam_touch_mode = 'G';
    } else {
        uint32_t g10 = mmio_read32(g_tlmm_va, GPIO10_IO) & 1u;
        uint32_t g11 = mmio_read32(g_tlmm_va, GPIO11_IO) & 1u;
        uint32_t lines_nib = ((g10 << 1) | g11) & 0xfu;
        pbam_touch_mode = 'F';
        g_pbam_touch_raw = (lines_nib << 28) |
                           ((uint32_t)(grc & 0xff) << 16) |
                           ((uint32_t)id[0] << 8) | (uint32_t)id[1];
    }

    pbam_touch_id = ((uint32_t)id[0] << 16) | ((uint32_t)id[1] << 8) | (uint32_t)id[2];

    if (pbam_touch_mode == 'Q' || pbam_touch_mode == 'G') {
        uint8_t bs = 0;
        if (pbam_touch_xfer(0x21u, &bs, 1u) == 0) {
            pbam_touch_bs = bs;
        }
        uint8_t fw[4] = {0, 0, 0, 0};
        if (pbam_touch_xfer(0x22u, fw, 4u) == 0) {
            g_pbam_touch_fw = ((uint32_t)fw[0] << 24) | ((uint32_t)fw[1] << 16) |
                              ((uint32_t)fw[2] << 8) | (uint32_t)fw[3];
        }
        uint8_t cmd_clr = 0x62u;
        uint8_t cmd_on  = 0x10u;
        (void)pbam_gpio_i2c_xfer(SEC_ADDR, &cmd_clr, 1u, nullptr, 0u);
        (void)pbam_gpio_i2c_xfer(SEC_ADDR, &cmd_on, 1u, nullptr, 0u);
        g_pbam_touch_g65 = mmio_read32(g_tlmm_va, GPIO65_IO) & 1u;
    }
    if (pbam_touch_mode == 'Q' || pbam_touch_mode == 'G') {
        (void)pbam_touch_hid_start();
    }
    pbam_touch_stamp();
    thread_t th = THREAD_NULL;
    if (kernel_thread_start(pbam_touch_poll_thread, NULL, &th) == KERN_SUCCESS) {
        thread_deallocate(th);
    }
}
