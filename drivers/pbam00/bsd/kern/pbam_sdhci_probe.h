/* PBAM00 v241 SDM450 SDHCI (7824900.sdhci) 24MHz 8-bit SDR eMMC rootfs reader */
#ifndef PBAM_SDHCI_PROBE_H
#define PBAM_SDHCI_PROBE_H

#include <stdint.h>
#include <mach/vm_types.h>

extern vm_offset_t ml_io_map(vm_offset_t phys_addr, vm_size_t size);
extern void pbam_fb_print_ext(uint32_t row, const char *s, uint32_t fg);
extern void _disable_preemption(void);
extern void _enable_preemption(void);
extern uint64_t kvtophys(vm_offset_t addr);

static volatile uint8_t *g_pbam_sdhc = NULL;
static int g_pbam_emmc_ready = 0;
static int g_pbam_emmc_dma = 0;
static uint16_t g_pbam_emmc_dma_err = 0;
static uint32_t g_pbam_emmc_bus8 = 0;
static uint32_t g_pbam_emmc_root = 0;
static uint32_t g_pbam_emmc_pages = 0;
#define PBAM_DATAVAR_LBA_BASE  44777472u /* userdata 25903104 + 9 GiB (18874368 sec) */
#define PBAM_DATAVAR_NSEC      1048576u  /* 512 MiB = 131072 * 4KiB blocks */
static uint32_t g_pbam_emmc_reads = 0;
volatile int g_pbam_emmc_wdma = 1;
volatile uint32_t g_pbam_emmc_writes = 0;
volatile uint16_t g_pbam_emmc_werr = 0;
volatile uint8_t g_pbam_datavar_mode = 'N';
static volatile uint32_t g_pbam_emmc_spin = 0;
volatile uint64_t g_pbam_emmc_ticks = 0;
volatile uint64_t g_pbam_emmc_sectors = 0;
static uint16_t g_pbam_emmc_clk = 0;
static uint16_t g_pbam_emmc_err = 0;
typedef struct __attribute__((packed)) {
    uint16_t attr;
    uint16_t len;
    uint32_t addr;
} pbam_adma2_desc_t;
static pbam_adma2_desc_t g_pbam_adma_desc[8] __attribute__((aligned(64)));
static uint8_t g_pbam_hc_ctrl1_pio = 0x24u;
static uint8_t g_pbam_sdma_buf[65536] __attribute__((aligned(16384)));

static __attribute__((noinline, minsize)) void pbam_sd_delay(uint32_t n) {
    for (volatile uint32_t i = 0; i < n; i++) __asm__ volatile("nop");
}

static __attribute__((noinline, minsize)) void pbam_sd_hex(char *dst, uint32_t v, int n) {
    static const char hx[] = "0123456789ABCDEF";
    for (int i = n - 1; i >= 0; i--) {
        dst[i] = hx[v & 0xFu];
        v >>= 4;
    }
}

static __attribute__((noinline, minsize)) void pbam_dcache_civac(const void *addr, uint32_t len) {
    uintptr_t p = (uintptr_t)addr & ~(uintptr_t)63u;
    uintptr_t end = (uintptr_t)addr + len;
    __asm__ volatile("dsb sy" ::: "memory");
    for (; p < end; p += 64u) {
        __asm__ volatile("dc civac, %0" :: "r"(p) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

static __attribute__((noinline, minsize)) void pbam_dcache_ivac(const void *addr, uint32_t len) {
    uintptr_t p = (uintptr_t)addr & ~(uintptr_t)63u;
    uintptr_t end = (uintptr_t)addr + len;
    __asm__ volatile("dsb sy" ::: "memory");
    for (; p < end; p += 64u) {
        __asm__ volatile("dc ivac, %0" :: "r"(p) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

static __attribute__((noinline, minsize)) uint32_t pbam_sd_clkon(volatile uint32_t *reg) {
    uint32_t v = *reg;
    if (v & 0x80000000u) {
        *reg = v | 1u;
        __asm__ volatile("dsb sy":::"memory");
        for (int i = 0; i < 50000; i++) {
            v = *reg;
            if ((v & 0x80000000u) == 0) break;
        }
    }
    return v;
}

static __attribute__((noinline, minsize)) uint32_t pbam_sd_pwrack(volatile uint8_t *sd) {
    uint32_t s = *(volatile uint32_t *)(sd + 0xDC);
    if (s) {
        *(volatile uint32_t *)(sd + 0xE4) = s;
        __asm__ volatile("dsb sy":::"memory");
        uint32_t ctl = *(volatile uint32_t *)(sd + 0xE8);
        if (s & 0x3u) ctl |= 0x1u;
        if (s & 0xCu) ctl |= 0x4u;
        *(volatile uint32_t *)(sd + 0xE8) = ctl;
        __asm__ volatile("dsb sy":::"memory");
    }
    return s;
}

static __attribute__((noinline, minsize)) void pbam_sd_rst(volatile uint8_t *hc, uint8_t m) {
    *(volatile uint8_t *)(hc + 0x2F) = m;
    __asm__ volatile("dsb sy":::"memory");
    for (int i = 0; i < 50000; i++) {
        if ((*(volatile uint8_t *)(hc + 0x2F) & m) == 0) break;
    }
}

static __attribute__((noinline, minsize)) void pbam_sd_setclk(volatile uint8_t *hc, uint16_t div_hi) {
    *(volatile uint16_t *)(hc + 0x2C) = 0u;
    __asm__ volatile("dsb sy":::"memory");
    *(volatile uint16_t *)(hc + 0x2C) = (uint16_t)(div_hi | 0x0001u);
    __asm__ volatile("dsb sy":::"memory");
    for (int i = 0; i < 50000; i++) {
        if (*(volatile uint16_t *)(hc + 0x2C) & 0x0002u) break;
    }
    *(volatile uint16_t *)(hc + 0x2C) = (uint16_t)(div_hi | 0x0007u);
    __asm__ volatile("dsb sy":::"memory");
}

static __attribute__((noinline, minsize)) int pbam_sd_poll(
    volatile uint8_t *hc,
    uint16_t mask,
    uint16_t *err_out,
    uint16_t *nrm_out,
    uint16_t to_err
) {
    uint16_t nrm = 0;
    uint16_t wmask = (uint16_t)(mask | 0x8000u);
    for (int i = 0; i < 200000; i++) {
        nrm = *(volatile uint16_t *)(hc + 0x30);
        if (nrm & wmask) break;
    }
    *nrm_out = nrm;
    if (nrm & 0x8000u) {
        uint16_t e = *(volatile uint16_t *)(hc + 0x32);
        *err_out = e ? e : 0xE001u;
        pbam_sd_rst(hc, 0x06u);
        return 0;
    }
    if (!(nrm & mask)) {
        *err_out = to_err;
        pbam_sd_rst(hc, 0x06u);
        return 0;
    }
    *(volatile uint16_t *)(hc + 0x30) = mask;
    __asm__ volatile("dsb sy":::"memory");
    return 1;
}

static __attribute__((noinline, minsize)) int pbam_sd_cmd(
    volatile uint8_t *hc,
    uint16_t cmd_reg,
    uint32_t arg,
    int is_r1b,
    uint32_t *resp0_out,
    uint16_t *err_out,
    uint16_t *nrm_out
) {
    uint32_t mask = is_r1b ? 0x03u : 0x01u;
    for (int i = 0; i < 50000; i++) {
        if ((*(volatile uint32_t *)(hc + 0x24) & mask) == 0) break;
    }
    *(volatile uint16_t *)(hc + 0x30) = 0xFFFFu;
    *(volatile uint16_t *)(hc + 0x32) = 0xFFFFu;
    *(volatile uint8_t  *)(hc + 0x2E) = 0x0Eu;
    *(volatile uint32_t *)(hc + 0x08) = arg;
    *(volatile uint16_t *)(hc + 0x0C) = 0u;
    __asm__ volatile("dsb sy":::"memory");
    *(volatile uint16_t *)(hc + 0x0E) = cmd_reg;
    __asm__ volatile("dsb sy":::"memory");

    if (!pbam_sd_poll(hc, 0x0001u, err_out, nrm_out, 0xEE03u)) return -1;
    *resp0_out = *(volatile uint32_t *)(hc + 0x10);

    if (is_r1b) {
        if (!pbam_sd_poll(hc, 0x0002u, err_out, nrm_out, 0xEE05u)) {
            if (*err_out == 0xEE05u && (*(volatile uint32_t *)(hc + 0x24) & (1u << 20)) != 0) {
                *err_out = 0;
                return 0;
            }
            return -1;
        }
    }
    *err_out = 0;
    return 0;
}

static __attribute__((noinline, minsize)) void pbam_emmc_abort_card(volatile uint8_t *hc) {
    uint32_t r0 = 0;
    uint16_t e = 0, n = 0;
    *(volatile uint8_t *)(hc + 0x28) = g_pbam_hc_ctrl1_pio;
    __asm__ volatile("dsb sy" ::: "memory");
    pbam_sd_rst(hc, 0x06u);
    (void)pbam_sd_cmd(hc, 0x0C1Bu, 0u, 1, &r0, &e, &n);
    pbam_sd_rst(hc, 0x06u);
    pbam_sd_delay(10000u);
}

__attribute__((noinline, minsize)) int pbam_emmc_read(
    uint32_t lba,
    uint32_t nsec,
    void *dst,
    uint16_t *err_out,
    uint16_t *nrm_out
) {
    volatile uint8_t *hc = g_pbam_sdhc;
    if (!hc || !g_pbam_emmc_ready) { *err_out = 0xEE00u; return -1; }
    uint32_t *d = (uint32_t *)dst;
    *(volatile uint8_t *)(hc + 0x28) = g_pbam_hc_ctrl1_pio;
    __asm__ volatile("dsb sy" ::: "memory");

    while (nsec > 0) {
        uint32_t chunk = (nsec > 128u) ? 128u : nsec;
        for (int i = 0; i < 50000; i++) {
            if ((*(volatile uint32_t *)(hc + 0x24) & 0x03u) == 0) break;
        }
        *(volatile uint16_t *)(hc + 0x30) = 0xFFFFu;
        *(volatile uint16_t *)(hc + 0x32) = 0xFFFFu;
        *(volatile uint8_t  *)(hc + 0x2E) = 0x0Eu;
        *(volatile uint16_t *)(hc + 0x04) = 512u;
        *(volatile uint16_t *)(hc + 0x06) = (uint16_t)chunk;
        *(volatile uint32_t *)(hc + 0x08) = lba;
        *(volatile uint16_t *)(hc + 0x0C) = (chunk == 1u) ? 0x0010u : 0x0036u;
        __asm__ volatile("dsb sy":::"memory");
        *(volatile uint16_t *)(hc + 0x0E) = (chunk == 1u) ? 0x113Au : 0x123Au;
        __asm__ volatile("dsb sy":::"memory");

        if (!pbam_sd_poll(hc, 0x0001u, err_out, nrm_out, 0xEE03u)) return -1;
        for (uint32_t b = 0; b < chunk; b++) {
            if (!pbam_sd_poll(hc, 0x0020u, err_out, nrm_out, 0xEE04u)) return -1;
            if (d) {
                volatile uint32_t *fifo = (volatile uint32_t *)(hc + 0x20);
                for (int i = 0; i < 32; i++) {
                    d[0] = *fifo;
                    d[1] = *fifo;
                    d[2] = *fifo;
                    d[3] = *fifo;
                    d += 4;
                }
            } else {
                volatile uint32_t *fifo = (volatile uint32_t *)(hc + 0x20);
                for (int i = 0; i < 32; i++) {
                    (void)*fifo; (void)*fifo; (void)*fifo; (void)*fifo;
                }
            }
        }
        if (!pbam_sd_poll(hc, 0x0002u, err_out, nrm_out, 0xEE05u)) return -1;
        lba += chunk;
        nsec -= chunk;
    }
    *err_out = 0;
    return 0;
}

static __attribute__((noinline, minsize)) int pbam_emmc_read_adma2(
    uint32_t lba,
    uint32_t nsec,
    void *dst,
    uint16_t *err_out,
    uint16_t *nrm_out
) {
    volatile uint8_t *hc = g_pbam_sdhc;
    if (!hc || !g_pbam_emmc_ready) { *err_out = 0xEE00u; return -1; }
    uint64_t dma_pa = kvtophys((vm_offset_t)g_pbam_sdma_buf);
    uint64_t desc_pa = kvtophys((vm_offset_t)&g_pbam_adma_desc[0]);
    if (!dma_pa || (dma_pa >> 32) != 0 || !desc_pa || (desc_pa >> 32) != 0) {
        *err_out = 0xED01u;
        return -1;
    }

    uint8_t *outp = (uint8_t *)dst;
    while (nsec > 0) {
        uint32_t chunk = (nsec > 128u) ? 128u : nsec;
        uint32_t bytes = chunk * 512u;
        for (int i = 0; i < 50000; i++) {
            if ((*(volatile uint32_t *)(hc + 0x24) & 0x03u) == 0) break;
        }
        g_pbam_adma_desc[0].attr = 0x0023u; /* VALID | END | TRAN */
        g_pbam_adma_desc[0].len  = (bytes == 65536u) ? 0u : (uint16_t)bytes;
        g_pbam_adma_desc[0].addr = (uint32_t)dma_pa;
        pbam_dcache_civac(&g_pbam_adma_desc[0], 64u);
        pbam_dcache_civac(g_pbam_sdma_buf, bytes);

        *(volatile uint8_t  *)(hc + 0x28) = (uint8_t)(g_pbam_hc_ctrl1_pio | 0x10u); /* 32-bit ADMA2 */
        *(volatile uint16_t *)(hc + 0x30) = 0xFFFFu;
        *(volatile uint16_t *)(hc + 0x32) = 0xFFFFu;
        *(volatile uint8_t  *)(hc + 0x2E) = 0x0Eu;
        *(volatile uint32_t *)(hc + 0x58) = (uint32_t)desc_pa;
        *(volatile uint32_t *)(hc + 0x5C) = 0u;
        *(volatile uint16_t *)(hc + 0x04) = 512u;
        *(volatile uint16_t *)(hc + 0x06) = (uint16_t)chunk;
        *(volatile uint32_t *)(hc + 0x08) = lba;
        *(volatile uint16_t *)(hc + 0x0C) = (chunk == 1u) ? 0x0011u : 0x0037u;
        __asm__ volatile("dsb sy" ::: "memory");
        *(volatile uint16_t *)(hc + 0x0E) = (chunk == 1u) ? 0x113Au : 0x123Au;
        __asm__ volatile("dsb sy" ::: "memory");

        int done = 0;
        for (int i = 0; i < 2000000; i++) {
            uint16_t nrm = *(volatile uint16_t *)(hc + 0x30);
            if (nrm & 0x8000u) {
                *nrm_out = nrm;
                uint16_t e = *(volatile uint16_t *)(hc + 0x32);
                if (e == 0x0200u) {
                    uint8_t aes = *(volatile uint8_t *)(hc + 0x54);
                    e = (uint16_t)(0xA000u | aes);
                }
                *err_out = e ? e : 0xED02u;
                pbam_emmc_abort_card(hc);
                return -1;
            }
            if (nrm & 0x0002u) {
                *nrm_out = nrm;
                *(volatile uint16_t *)(hc + 0x30) = (uint16_t)(nrm & 0x000Bu);
                __asm__ volatile("dsb sy" ::: "memory");
                done = 1;
                break;
            }
        }
        if (!done) {
            *nrm_out = *(volatile uint16_t *)(hc + 0x30);
            *err_out = 0xED05u;
            pbam_emmc_abort_card(hc);
            return -1;
        }
        pbam_dcache_ivac(g_pbam_sdma_buf, bytes);
        if (outp && outp != g_pbam_sdma_buf) {
            uintptr_t da = (uintptr_t)outp;
            if (((da | bytes) & 7u) == 0u) {
                uint64_t *d64 = (uint64_t *)outp;
                const uint64_t *s64 = (const uint64_t *)g_pbam_sdma_buf;
                uint32_t nw = bytes >> 3;
                for (uint32_t i = 0; i < nw; i++) d64[i] = s64[i];
            } else {
                for (uint32_t i = 0; i < bytes; i++) outp[i] = g_pbam_sdma_buf[i];
            }
        }
        if (outp) outp += bytes;
        lba += chunk;
        nsec -= chunk;
    }
    *err_out = 0;
    return 0;
}

__attribute__((noinline, minsize)) int pbam_emmc_read_locked(
    uint32_t lba,
    uint32_t nsec,
    void *dst
) {
    uint8_t *p = (uint8_t *)dst;
    uint16_t e = 0, n = 0;
    while (nsec > 0) {
        uint32_t chunk = (nsec > 128u) ? 128u : nsec;
        uint64_t _et0 = 0, _et1 = 0;
        __asm__ volatile("mrs %0, cntvct_el0" : "=r"(_et0));
        _disable_preemption();
        while (__atomic_test_and_set(&g_pbam_emmc_spin, __ATOMIC_ACQUIRE)) {
            __asm__ volatile("yield" ::: "memory");
        }
        int rc;
        if (g_pbam_emmc_dma) {
            rc = pbam_emmc_read_adma2(lba, chunk, p, &e, &n);
            if (rc != 0) {
                g_pbam_emmc_dma = 0;
                g_pbam_emmc_dma_err = e;
                rc = pbam_emmc_read(lba, chunk, p, &e, &n);
            }
        } else {
            rc = pbam_emmc_read(lba, chunk, p, &e, &n);
        }
        __atomic_clear(&g_pbam_emmc_spin, __ATOMIC_RELEASE);
        _enable_preemption();
        __asm__ volatile("mrs %0, cntvct_el0" : "=r"(_et1));
        g_pbam_emmc_ticks += (_et1 - _et0);
        g_pbam_emmc_sectors += chunk;
        if (rc != 0) {
            g_pbam_emmc_err = e;
            if (g_pbam_emmc_root) {
                volatile uint64_t *sl = ({ extern volatile uint64_t pbam_dslot_buf[32]; pbam_dslot_buf; });
                uint64_t bs = sl[3] ? sl[3] : sl[0];
                if (bs) {
                    char t[4];
                    pbam_sd_hex(t, e, 4);
                    volatile char *o = (volatile char *)(uintptr_t)(bs + 480 + 7 + 13);
                    for (int k = 0; k < 4; k++) o[k] = t[k];
                    __asm__ volatile("dsb sy":::"memory");
                }
            }
            return -1;
        }
        lba += chunk;
        nsec -= chunk;
        if (p) p += chunk * 512u;
    }
    g_pbam_emmc_reads++;
    if (g_pbam_emmc_root && (g_pbam_emmc_reads <= 64u || (g_pbam_emmc_reads & 0xffu) == 0)) {
        volatile uint64_t *sl = ({ extern volatile uint64_t pbam_dslot_buf[32]; pbam_dslot_buf; });
        uint64_t bs = sl[3] ? sl[3] : sl[0];
        if (bs) {
            char t[6];
            pbam_sd_hex(t, g_pbam_emmc_reads, 6);
            volatile char *o = (volatile char *)(uintptr_t)(bs + 480 + 7 + 31);
            for (int k = 0; k < 6; k++) o[k] = t[k];
            __asm__ volatile("dsb sy":::"memory");
        }
    }
    return 0;
}

static __attribute__((noinline, minsize)) uint32_t pbam_sdhci_try_emmc_root(void) {
    static volatile uint32_t g_pbam_emmc_init_state = 0; /* 0=uninit, 1=initing, 2=done */
    uint32_t expected = 0u;
    if (!__atomic_compare_exchange_n(&g_pbam_emmc_init_state, &expected, 1u, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        while (__atomic_load_n(&g_pbam_emmc_init_state, __ATOMIC_ACQUIRE) != 2u) {
            __asm__ volatile("yield":::"memory");
        }
        return (g_pbam_emmc_root == 1) ? g_pbam_emmc_pages : 0u;
    }
    uint32_t pbam_ret = 0u;

    uint32_t ahb = 0xFFFFFFFFu, apps = 0xFFFFFFFFu, resp0 = 0, stage = 0;
    uint16_t err = 0, nrm = 0;

    vm_offset_t gcc_va = ml_io_map(0x01842000ULL, 0x1000u);
    if (gcc_va) {
        volatile uint32_t *gcc = (volatile uint32_t *)gcc_va;
        ahb  = pbam_sd_clkon(&gcc[0x1C / 4]);
        apps = pbam_sd_clkon(&gcc[0x18 / 4]);
    }
    if ((ahb & 0x80000000u) || (apps & 0x80000000u)) { g_pbam_emmc_err = 0xEE01u; { pbam_ret = 0u; goto pbam_init_done; } }

    vm_offset_t sd_va = ml_io_map(0x07824000ULL, 0x1000u);
    if (!sd_va) { g_pbam_emmc_err = 0xEE02u; { pbam_ret = 0u; goto pbam_init_done; } }

    volatile uint8_t *sd = (volatile uint8_t *)sd_va;
    volatile uint8_t *hc = sd + 0x900;

    *(volatile uint32_t *)(hc + 0x10C) = 0x00000A1Cu;
    *(volatile uint32_t *)(sd + 0x78)  = 0x00002001u;
    __asm__ volatile("dsb sy":::"memory");
    pbam_sd_rst(hc, 0x01u);

    pbam_sd_pwrack(sd);
    *(volatile uint32_t *)(hc + 0x11C) |= 0x04000000u;
    *(volatile uint8_t  *)(hc + 0x29) = 0x0Au;
    __asm__ volatile("dsb sy":::"memory");
    *(volatile uint8_t  *)(hc + 0x29) = 0x0Bu;
    __asm__ volatile("dsb sy":::"memory");
    for (int i = 0; i < 50000; i++) {
        if (*(volatile uint32_t *)(sd + 0xDC)) break;
    }
    pbam_sd_pwrack(sd);

    *(volatile uint8_t  *)(hc + 0x28) = 0x00u;
    *(volatile uint16_t *)(hc + 0x3E) = 0x0000u;
    pbam_sd_setclk(hc, 0xFF00u);

    *(volatile uint16_t *)(hc + 0x38) = 0;
    *(volatile uint16_t *)(hc + 0x3A) = 0;
    *(volatile uint16_t *)(hc + 0x34) = 0x003Bu;
    *(volatile uint16_t *)(hc + 0x36) = 0xFFFFu;
    *(volatile uint16_t *)(hc + 0x30) = 0xFFFFu;
    *(volatile uint16_t *)(hc + 0x32) = 0xFFFFu;
    *(volatile uint8_t  *)(hc + 0x2E) = 0x0Eu;
    __asm__ volatile("dsb sy":::"memory");
    pbam_sd_delay(20000u);

    uint32_t r0 = 0;
    uint16_t e = 0, n = 0;
    for (uint32_t rca = 2u; rca >= 1u; rca--) {
        if (pbam_sd_cmd(hc, 0x051Bu, rca << 16, 1, &r0, &e, &n) == 0) break;
    }
    pbam_sd_cmd(hc, 0x0000u, 0u, 0, &r0, &err, &nrm);
    pbam_sd_delay(10000u);

    for (int tries = 0; tries < 200; tries++) {
        if (pbam_sd_cmd(hc, 0x0102u, 0x40FF8080u, 0, &resp0, &err, &nrm) != 0) break;
        if (resp0 & 0x80000000u) { stage = 1; break; }
        pbam_sd_delay(20000u);
    }
    if (stage == 1 && pbam_sd_cmd(hc, 0x0209u, 0u, 0, &r0, &err, &nrm) == 0) stage = 2;
    if (stage == 2 && pbam_sd_cmd(hc, 0x031Au, 2u << 16, 0, &r0, &err, &nrm) == 0) stage = 3;
    if (stage == 3 && pbam_sd_cmd(hc, 0x071Bu, 2u << 16, 1, &r0, &err, &nrm) == 0) stage = 4;

    if (stage == 4) {
        g_pbam_sdhc = hc;
        g_pbam_emmc_ready = 1;
        if (pbam_sd_cmd(hc, 0x061Bu, 0x03B70200u, 1, &r0, &e, &n) == 0) {
            *(volatile uint8_t *)(hc + 0x28) = 0x20u;
            __asm__ volatile("dsb sy":::"memory");
            g_pbam_emmc_bus8 = 1;
        }
        int hs_ok = 0;
        if (g_pbam_emmc_bus8 && pbam_sd_cmd(hc, 0x061Bu, 0x03B90100u, 1, &r0, &e, &n) == 0) {
            *(volatile uint8_t *)(hc + 0x28) = 0x24u; /* 8-bit + High Speed Enable */
            __asm__ volatile("dsb sy":::"memory");
            pbam_sd_setclk(hc, 0x0200u); /* div 4 = 48 MHz */
            uint8_t tst[512];
            uint16_t te = 0, tn = 0;
            if (pbam_emmc_read(25903104u, 1u, tst, &te, &tn) == 0 &&
                tst[0] == 'S' && tst[1] == 'H' && tst[2] == 'N' && tst[3] == 'G' &&
                tst[4] == 'R' && tst[5] == 'O' && tst[6] == 'O' && tst[7] == 'T' &&
                pbam_emmc_read(25903104u, 64u, NULL, &te, &tn) == 0) {
                hs_ok = 1;
            } else {
                *(volatile uint8_t *)(hc + 0x28) = 0x20u;
                __asm__ volatile("dsb sy":::"memory");
                pbam_sd_setclk(hc, 0x0400u);
            }
        }
        if (!hs_ok) {
            pbam_sd_setclk(hc, 0x0400u);
        }
        g_pbam_hc_ctrl1_pio = *(volatile uint8_t *)(hc + 0x28);
        g_pbam_emmc_clk = *(volatile uint16_t *)(hc + 0x2C);

        uint8_t vh[512];
        if (pbam_emmc_read(25903104u, 1u, vh, &err, &nrm) == 0 &&
            vh[0] == 'S' && vh[1] == 'H' && vh[2] == 'N' && vh[3] == 'G' &&
            vh[4] == 'R' && vh[5] == 'O' && vh[6] == 'O' && vh[7] == 'T') {
            uint32_t ver = (uint32_t)vh[8] | ((uint32_t)vh[9] << 8) | ((uint32_t)vh[10] << 16) | ((uint32_t)vh[11] << 24);
            uint32_t cnt = (uint32_t)vh[12] | ((uint32_t)vh[13] << 8) | ((uint32_t)vh[14] << 16) | ((uint32_t)vh[15] << 24);
            if (ver == 1u && cnt >= 1u && cnt <= 3u) {
                uint64_t w0_size = 0;
                for (int bi = 0; bi < 8; bi++) w0_size |= ((uint64_t)vh[64 + bi]) << (bi * 8);
                g_pbam_emmc_root = 2;
                g_pbam_emmc_pages = (uint32_t)(w0_size >> 12);
                g_pbam_emmc_err = 0;
                /* 32-bit ADMA2 byte-for-byte self-test (1, 64, 128 sectors) after SHNGROOT is safely detected */
                {
                    uint64_t pa0 = kvtophys((vm_offset_t)&g_pbam_sdma_buf[0]);
                    uint64_t dpa = kvtophys((vm_offset_t)&g_pbam_adma_desc[0]);
                    int contig = (pa0 != 0 && (pa0 >> 32) == 0 && dpa != 0 && (dpa >> 32) == 0);
                    for (uint32_t off = 16384u; contig && off < 65536u; off += 16384u) {
                        if (kvtophys((vm_offset_t)&g_pbam_sdma_buf[off]) != pa0 + off) contig = 0;
                    }
                    if (!contig) {
                        g_pbam_emmc_dma_err = 0xED10u;
                    } else {
                        static uint8_t pio_ref[65536];
                        static uint8_t dma_tst[65536];
                        static const uint32_t kLens[3] = { 1u, 64u, 128u };
                        uint16_t de = 0, dn = 0;
                        int ok = 1;
                        for (int ti = 0; ti < 3 && ok; ti++) {
                            uint32_t ns = kLens[ti];
                            uint32_t nb = ns * 512u;
                            if (pbam_emmc_read(25903104u, ns, pio_ref, &de, &dn) != 0 ||
                                pbam_emmc_read_adma2(25903104u, ns, dma_tst, &de, &dn) != 0) {
                                ok = 0;
                                break;
                            }
                            for (uint32_t i = 0; i < nb; i++) {
                                if (pio_ref[i] != dma_tst[i]) {
                                    ok = 0;
                                    de = (uint16_t)(0xED11u + (uint16_t)ti);
                                    break;
                                }
                            }
                        }
                        if (ok) {
                            g_pbam_emmc_dma = 1;
                            g_pbam_emmc_dma_err = 0;
                        } else {
                            g_pbam_emmc_dma = 0;
                            g_pbam_emmc_dma_err = de ? de : 0xED14u;
                            pbam_emmc_abort_card(hc);
                        }
                    }
                }
                { pbam_ret = 0u; goto pbam_init_done; }
            }
        }
        if (pbam_emmc_read(25903104u + 2u, 1u, vh, &err, &nrm) == 0) {
            if (vh[0] == 'H' && (vh[1] == '+' || vh[1] == 'X')) {
                uint32_t bsz = ((uint32_t)vh[40] << 24) | ((uint32_t)vh[41] << 16) | ((uint32_t)vh[42] << 8) | vh[43];
                uint32_t tblk = ((uint32_t)vh[44] << 24) | ((uint32_t)vh[45] << 16) | ((uint32_t)vh[46] << 8) | vh[47];
                if (bsz == 4096u && tblk >= 1024u && tblk <= 12000000u) {
                    g_pbam_emmc_root = 1;
                    g_pbam_emmc_pages = tblk;
                    g_pbam_emmc_err = 0;
                    { pbam_ret = tblk; goto pbam_init_done; }
                }
                err = 0xEE07u;
            } else {
                err = 0xEE06u;
            }
        }
    } else {
        g_pbam_emmc_clk = *(volatile uint16_t *)(hc + 0x2C);
    }
    g_pbam_emmc_err = err;
    { pbam_ret = 0u; goto pbam_init_done; }
pbam_init_done:
    __atomic_store_n(&g_pbam_emmc_init_state, 2u, __ATOMIC_RELEASE);
    return pbam_ret;
}

static __attribute__((noinline, minsize)) void pbam_sdhci_probe(void) {
    char msg[64];
    int p = 0;
    msg[p++] = 'S'; msg[p++] = 'D'; msg[p++] = ':'; msg[p++] = '8';
    pbam_sd_hex(msg + p, g_pbam_emmc_bus8, 1); p += 1;
    msg[p++] = ' '; msg[p++] = 'K';
    pbam_sd_hex(msg + p, g_pbam_emmc_clk, 4); p += 4;
    msg[p++] = ' '; msg[p++] = 'E';
    pbam_sd_hex(msg + p, g_pbam_emmc_err, 4); p += 4;
    msg[p++] = ' '; msg[p++] = 'E'; msg[p++] = 'M';
    pbam_sd_hex(msg + p, g_pbam_emmc_root, 1); p += 1;
    msg[p++] = ' '; msg[p++] = 'P';
    pbam_sd_hex(msg + p, g_pbam_emmc_pages, 5); p += 5;
    msg[p++] = ' '; msg[p++] = 'R'; msg[p++] = 'C';
    pbam_sd_hex(msg + p, g_pbam_emmc_reads, 6); p += 6;
    msg[p++] = 'A';
    msg[p++] = g_pbam_emmc_dma ? '1' : '0';
    pbam_sd_hex(msg + p, g_pbam_emmc_dma_err, 4); p += 4;
    msg[p] = 0;

    volatile uint64_t *slot = ({ extern volatile uint64_t pbam_dslot_buf[32]; pbam_dslot_buf; });
    uint64_t base = slot[3] ? slot[3] : slot[0];
    if (base) {
        volatile char *out = (volatile char *)(uintptr_t)(base + 480 + 7);
        for (int k = 0; k < p && k < 66; k++) out[k] = msg[k];
        __asm__ volatile("dsb sy":::"memory");
    }
    pbam_fb_print_ext(11, msg, 0x0044ffffu);
}

static __attribute__((noinline, minsize)) int pbam_emmc_wait_dat0(volatile uint8_t *hc) {
    for (int i = 0; i < 4000000; i++) {
        if ((*(volatile uint32_t *)(hc + 0x24) & (1u << 20)) != 0u) return 1;
    }
    return 0;
}

static __attribute__((noinline, minsize)) int pbam_sd_poll_long(
    volatile uint8_t *hc,
    uint16_t mask,
    int max_iter,
    uint16_t *err_out,
    uint16_t *nrm_out,
    uint16_t to_err
) {
    uint16_t nrm = 0;
    uint16_t wmask = (uint16_t)(mask | 0x8000u);
    for (int i = 0; i < max_iter; i++) {
        nrm = *(volatile uint16_t *)(hc + 0x30);
        if (nrm & wmask) break;
    }
    *nrm_out = nrm;
    if (nrm & 0x8000u) {
        uint16_t e = *(volatile uint16_t *)(hc + 0x32);
        *err_out = e ? e : 0xE011u;
        pbam_emmc_abort_card(hc);
        return 0;
    }
    if (!(nrm & mask)) {
        *err_out = to_err;
        pbam_emmc_abort_card(hc);
        return 0;
    }
    *(volatile uint16_t *)(hc + 0x30) = mask;
    __asm__ volatile("dsb sy" ::: "memory");
    return 1;
}

static __attribute__((noinline, minsize)) int pbam_emmc_write_pio(
    uint32_t lba,
    uint32_t nsec,
    const void *src,
    uint16_t *err_out,
    uint16_t *nrm_out
) {
    volatile uint8_t *hc = g_pbam_sdhc;
    if (!hc || !g_pbam_emmc_ready) { *err_out = 0xEE00u; return -1; }
    const uint32_t *s = (const uint32_t *)src;
    *(volatile uint8_t *)(hc + 0x28) = g_pbam_hc_ctrl1_pio;
    __asm__ volatile("dsb sy" ::: "memory");

    while (nsec > 0) {
        uint32_t chunk = (nsec > 128u) ? 128u : nsec;
        for (int i = 0; i < 50000; i++) {
            if ((*(volatile uint32_t *)(hc + 0x24) & 0x03u) == 0u) break;
        }
        if (!pbam_emmc_wait_dat0(hc)) {
            *err_out = 0xEC01u;
            pbam_emmc_abort_card(hc);
            return -1;
        }
        *(volatile uint16_t *)(hc + 0x30) = 0xFFFFu;
        *(volatile uint16_t *)(hc + 0x32) = 0xFFFFu;
        *(volatile uint8_t  *)(hc + 0x2E) = 0x0Eu;
        *(volatile uint16_t *)(hc + 0x04) = 512u;
        *(volatile uint16_t *)(hc + 0x06) = (uint16_t)chunk;
        *(volatile uint32_t *)(hc + 0x08) = lba;
        *(volatile uint16_t *)(hc + 0x0C) = (chunk == 1u) ? 0x0000u : 0x0026u;
        __asm__ volatile("dsb sy" ::: "memory");
        *(volatile uint16_t *)(hc + 0x0E) = (chunk == 1u) ? 0x183Au : 0x193Au;
        __asm__ volatile("dsb sy" ::: "memory");

        if (!pbam_sd_poll_long(hc, 0x0001u, 200000, err_out, nrm_out, 0xEC03u)) return -1;
        for (uint32_t b = 0; b < chunk; b++) {
            if (!pbam_sd_poll_long(hc, 0x0010u, 2000000, err_out, nrm_out, 0xEC04u)) return -1;
            volatile uint32_t *fifo = (volatile uint32_t *)(hc + 0x20);
            for (int i = 0; i < 32; i++) {
                *fifo = s[0];
                *fifo = s[1];
                *fifo = s[2];
                *fifo = s[3];
                s += 4;
            }
            __asm__ volatile("dsb sy" ::: "memory");
        }
        if (!pbam_sd_poll_long(hc, 0x0002u, 4000000, err_out, nrm_out, 0xEC05u)) return -1;
        if (!pbam_emmc_wait_dat0(hc)) {
            *err_out = 0xEC06u;
            pbam_emmc_abort_card(hc);
            return -1;
        }
        lba += chunk;
        nsec -= chunk;
    }
    *err_out = 0;
    return 0;
}

static __attribute__((noinline, minsize)) int pbam_emmc_write_adma2(
    uint32_t lba,
    uint32_t nsec,
    const void *src,
    uint16_t *err_out,
    uint16_t *nrm_out
) {
    volatile uint8_t *hc = g_pbam_sdhc;
    if (!hc || !g_pbam_emmc_ready) { *err_out = 0xEE00u; return -1; }
    uint64_t dma_pa = kvtophys((vm_offset_t)g_pbam_sdma_buf);
    uint64_t desc_pa = kvtophys((vm_offset_t)&g_pbam_adma_desc[0]);
    if (!dma_pa || (dma_pa >> 32) != 0 || !desc_pa || (desc_pa >> 32) != 0) {
        *err_out = 0xEA01u;
        return -1;
    }

    const uint8_t *inp = (const uint8_t *)src;
    while (nsec > 0) {
        uint32_t chunk = (nsec > 128u) ? 128u : nsec;
        uint32_t bytes = chunk * 512u;
        for (int i = 0; i < 50000; i++) {
            if ((*(volatile uint32_t *)(hc + 0x24) & 0x03u) == 0u) break;
        }
        if (!pbam_emmc_wait_dat0(hc)) {
            *err_out = 0xEA02u;
            pbam_emmc_abort_card(hc);
            return -1;
        }
        if (inp != g_pbam_sdma_buf) {
            uintptr_t sa = (uintptr_t)inp;
            if (((sa | bytes) & 7u) == 0u) {
                uint64_t *d64 = (uint64_t *)g_pbam_sdma_buf;
                const uint64_t *s64 = (const uint64_t *)inp;
                uint32_t nw = bytes >> 3;
                for (uint32_t i = 0; i < nw; i++) d64[i] = s64[i];
            } else {
                for (uint32_t i = 0; i < bytes; i++) g_pbam_sdma_buf[i] = inp[i];
            }
        }
        g_pbam_adma_desc[0].attr = 0x0023u; /* VALID | END | TRAN */
        g_pbam_adma_desc[0].len  = (bytes == 65536u) ? 0u : (uint16_t)bytes;
        g_pbam_adma_desc[0].addr = (uint32_t)dma_pa;
        pbam_dcache_civac(&g_pbam_adma_desc[0], 64u);
        pbam_dcache_civac(g_pbam_sdma_buf, bytes);

        *(volatile uint8_t  *)(hc + 0x28) = (uint8_t)(g_pbam_hc_ctrl1_pio | 0x10u); /* 32-bit ADMA2 */
        *(volatile uint16_t *)(hc + 0x30) = 0xFFFFu;
        *(volatile uint16_t *)(hc + 0x32) = 0xFFFFu;
        *(volatile uint8_t  *)(hc + 0x2E) = 0x0Eu;
        *(volatile uint32_t *)(hc + 0x58) = (uint32_t)desc_pa;
        *(volatile uint32_t *)(hc + 0x5C) = 0u;
        *(volatile uint16_t *)(hc + 0x04) = 512u;
        *(volatile uint16_t *)(hc + 0x06) = (uint16_t)chunk;
        *(volatile uint32_t *)(hc + 0x08) = lba;
        *(volatile uint16_t *)(hc + 0x0C) = (chunk == 1u) ? 0x0001u : 0x0027u;
        __asm__ volatile("dsb sy" ::: "memory");
        *(volatile uint16_t *)(hc + 0x0E) = (chunk == 1u) ? 0x183Au : 0x193Au;
        __asm__ volatile("dsb sy" ::: "memory");

        int done = 0;
        for (int i = 0; i < 4000000; i++) {
            uint16_t nrm = *(volatile uint16_t *)(hc + 0x30);
            if (nrm & 0x8000u) {
                *nrm_out = nrm;
                uint16_t e = *(volatile uint16_t *)(hc + 0x32);
                if (e == 0x0200u) {
                    uint8_t aes = *(volatile uint8_t *)(hc + 0x54);
                    e = (uint16_t)(0xB000u | aes);
                }
                *err_out = e ? e : 0xEA03u;
                pbam_emmc_abort_card(hc);
                return -1;
            }
            if (nrm & 0x0002u) {
                *nrm_out = nrm;
                *(volatile uint16_t *)(hc + 0x30) = (uint16_t)(nrm & 0x000Bu);
                __asm__ volatile("dsb sy" ::: "memory");
                done = 1;
                break;
            }
        }
        if (!done) {
            *nrm_out = *(volatile uint16_t *)(hc + 0x30);
            *err_out = 0xEA05u;
            pbam_emmc_abort_card(hc);
            return -1;
        }
        if (!pbam_emmc_wait_dat0(hc)) {
            *err_out = 0xEA06u;
            pbam_emmc_abort_card(hc);
            return -1;
        }
        inp += bytes;
        lba += chunk;
        nsec -= chunk;
    }
    *err_out = 0;
    return 0;
}

__attribute__((noinline, minsize)) int pbam_emmc_write_locked(
    uint32_t lba,
    uint32_t nsec,
    const void *src
) {
    if (!g_pbam_emmc_ready || !src || nsec == 0u ||
        lba < PBAM_DATAVAR_LBA_BASE ||
        (uint64_t)lba + (uint64_t)nsec > (uint64_t)PBAM_DATAVAR_LBA_BASE + (uint64_t)PBAM_DATAVAR_NSEC) {
        g_pbam_emmc_werr = 0xEBADu;
        return -1;
    }
    const uint8_t *p = (const uint8_t *)src;
    uint16_t e = 0, n = 0;
    while (nsec > 0) {
        uint32_t chunk = (nsec > 128u) ? 128u : nsec;
        _disable_preemption();
        while (__atomic_test_and_set(&g_pbam_emmc_spin, __ATOMIC_ACQUIRE)) {
            __asm__ volatile("yield" ::: "memory");
        }
        int rc;
        if (g_pbam_emmc_dma && g_pbam_emmc_wdma) {
            rc = pbam_emmc_write_adma2(lba, chunk, p, &e, &n);
            if (rc != 0) {
                g_pbam_emmc_wdma = 0;
                g_pbam_emmc_werr = e;
                rc = pbam_emmc_write_pio(lba, chunk, p, &e, &n);
            }
        } else {
            rc = pbam_emmc_write_pio(lba, chunk, p, &e, &n);
        }
        __atomic_clear(&g_pbam_emmc_spin, __ATOMIC_RELEASE);
        _enable_preemption();
        if (rc != 0) {
            g_pbam_emmc_werr = e;
            return -1;
        }
        lba += chunk;
        nsec -= chunk;
        p += chunk * 512u;
    }
    g_pbam_emmc_writes++;
    return 0;
}

int pbam_emmc_selftest_datavar(uint16_t *err_out) {
    static uint8_t orig[512] __attribute__((aligned(64)));
    static uint8_t pat[512] __attribute__((aligned(64)));
    static uint8_t rb[512] __attribute__((aligned(64)));
    if (pbam_emmc_read_locked(PBAM_DATAVAR_LBA_BASE, 1u, orig) != 0) {
        if (err_out) *err_out = 0xE501u;
        return -1;
    }
    static const char kMagic[8] = { 'P', 'B', 'A', 'M', 'W', 'R', '0', '1' };
    for (uint32_t i = 0; i < 8u; i++) pat[i] = (uint8_t)kMagic[i];
    for (uint32_t i = 8u; i < 512u; i++) pat[i] = (uint8_t)(i ^ 0xA5u);

    if (pbam_emmc_write_locked(PBAM_DATAVAR_LBA_BASE, 1u, pat) != 0) {
        if (err_out) *err_out = g_pbam_emmc_werr ? g_pbam_emmc_werr : 0xE502u;
        return -1;
    }
    for (uint32_t i = 0; i < 512u; i++) rb[i] = 0u;
    if (pbam_emmc_read_locked(PBAM_DATAVAR_LBA_BASE, 1u, rb) != 0) {
        if (err_out) *err_out = 0xE503u;
        return -1;
    }
    for (uint32_t i = 0; i < 512u; i++) {
        if (rb[i] != pat[i]) {
            if (err_out) *err_out = 0xE504u;
            return -1;
        }
    }
    if (pbam_emmc_write_locked(PBAM_DATAVAR_LBA_BASE, 1u, orig) != 0) {
        if (err_out) *err_out = g_pbam_emmc_werr ? g_pbam_emmc_werr : 0xE505u;
        return -1;
    }
    for (uint32_t i = 0; i < 512u; i++) rb[i] = 0xFFu;
    if (pbam_emmc_read_locked(PBAM_DATAVAR_LBA_BASE, 1u, rb) != 0) {
        if (err_out) *err_out = 0xE506u;
        return -1;
    }
    for (uint32_t i = 0; i < 512u; i++) {
        if (rb[i] != orig[i]) {
            if (err_out) *err_out = 0xE507u;
            return -1;
        }
    }
    if (err_out) *err_out = 0;
    return 0;
}

int pbam_emmc_ensure_ready(void) {
    if (!g_pbam_emmc_ready) (void)pbam_sdhci_try_emmc_root();
    return g_pbam_emmc_ready ? 1 : 0;
}

int pbam_emmc_read_blocks(uint32_t lba, uint32_t nsec, void *dst) {
    if (!g_pbam_emmc_ready) return -1;
    return pbam_emmc_read_locked(lba, nsec, dst);
}

void *pbam_emmc_dma_buf(void) {
    return g_pbam_sdma_buf;
}

#endif /* PBAM_SDHCI_PROBE_H */
