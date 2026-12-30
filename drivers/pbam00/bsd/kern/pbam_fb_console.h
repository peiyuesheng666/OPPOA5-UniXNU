/* PBAM00 native 720x1520x4 XRGB8888 direct framebuffer text console (stride=2880, size=0x42cc00, mapped=0x42d000) */
#ifndef PBAM_FB_CONSOLE_H
#define PBAM_FB_CONSOLE_H

#include <stdint.h>
#include <mach/vm_types.h>

extern vm_offset_t ml_io_map(vm_offset_t phys_addr, vm_size_t size);
extern vm_offset_t ml_io_map_wcomb(vm_offset_t phys_addr, vm_size_t size);
extern volatile uint32_t *g_pbam_fb_ptr;
extern volatile int g_pbam_fb_console_en;
#define pbam_fb_ptr ((volatile uint8_t *)g_pbam_fb_ptr)

static const uint8_t pbam_font5x7[96][7] = {
 [' '-32]={0,0,0,0,0,0,0},
 ['!'-32]={4,4,4,4,4,0,4},
 ['#'-32]={10,31,10,10,31,10,0},
 ['('-32]={2,4,8,8,8,4,2},
 [')'-32]={8,4,2,2,2,4,8},
 ['+'-32]={0,4,4,31,4,4,0},
 [','-32]={0,0,0,0,4,4,8},
 ['-'-32]={0,0,0,31,0,0,0},
 ['.'-32]={0,0,0,0,0,12,12},
 ['/'-32]={1,2,2,4,8,8,16},
 ['0'-32]={14,17,19,21,25,17,14},
 ['1'-32]={4,12,4,4,4,4,14},
 ['2'-32]={14,17,1,6,8,16,31},
 ['3'-32]={14,17,1,6,1,17,14},
 ['4'-32]={2,6,10,18,31,2,2},
 ['5'-32]={31,16,30,1,1,17,14},
 ['6'-32]={6,8,16,30,17,17,14},
 ['7'-32]={31,1,2,4,8,8,8},
 ['8'-32]={14,17,17,14,17,17,14},
 ['9'-32]={14,17,17,15,1,2,12},
 [':'-32]={0,12,12,0,12,12,0},
 ['='-32]={0,0,31,0,31,0,0},
 ['>'-32]={16,8,4,2,4,8,16},
 ['['-32]={14,8,8,8,8,8,14},
 [']'-32]={14,2,2,2,2,2,14},
 ['_'-32]={0,0,0,0,0,0,31},
 ['A'-32]={14,17,17,31,17,17,17},
 ['B'-32]={30,17,17,30,17,17,30},
 ['C'-32]={14,17,16,16,16,17,14},
 ['D'-32]={30,17,17,17,17,17,30},
 ['E'-32]={31,16,16,30,16,16,31},
 ['F'-32]={31,16,16,30,16,16,16},
 ['G'-32]={14,17,16,23,17,17,15},
 ['H'-32]={17,17,17,31,17,17,17},
 ['I'-32]={14,4,4,4,4,4,14},
 ['J'-32]={7,2,2,2,18,18,12},
 ['K'-32]={17,18,20,24,20,18,17},
 ['L'-32]={16,16,16,16,16,16,31},
 ['M'-32]={17,27,21,21,17,17,17},
 ['N'-32]={17,25,21,19,17,17,17},
 ['O'-32]={14,17,17,17,17,17,14},
 ['P'-32]={30,17,17,30,16,16,16},
 ['Q'-32]={14,17,17,17,21,18,13},
 ['R'-32]={30,17,17,30,20,18,17},
 ['S'-32]={15,16,16,14,1,1,30},
 ['T'-32]={31,4,4,4,4,4,4},
 ['U'-32]={17,17,17,17,17,17,14},
 ['V'-32]={17,17,17,17,17,10,4},
 ['W'-32]={17,17,17,21,21,27,17},
 ['X'-32]={17,17,10,4,10,17,17},
 ['Y'-32]={17,17,10,4,4,4,4},
 ['Z'-32]={31,1,2,4,8,16,31},
};

static __attribute__((noinline, optsize)) void pbam_fb_putpx(uint32_t x, uint32_t y, uint32_t rgb) {
    if (x >= 720 || y >= 1520) return;
    g_pbam_fb_ptr[y * 720u + x] = rgb;
}

static __attribute__((noinline, optsize)) void pbam_fb_init_once(void) {
    if (g_pbam_fb_ptr) return;
    vm_offset_t va = ml_io_map_wcomb(0x90001000ULL, 0x42d000u);
    if (!va) va = ml_io_map(0x90001000ULL, 0x42d000u);
    if (!va) return;
    g_pbam_fb_ptr = (volatile uint32_t *)va;
    /* Fast 64-bit clear of entire 720x1520x4 (0x42cc00 bytes) to pure dark black */
    volatile uint64_t *q = (volatile uint64_t *)va;
    for (uint32_t i = 0; i < (0x42cc00u / 8u); i++) q[i] = 0x000c0c0c000c0c0cULL;
    /* Top green accent bar (16 rows) */
    for (uint32_t y = 0; y < 16; y++)
        for (uint32_t x = 0; x < 720; x++)
            pbam_fb_putpx(x, y, 0x0000cc66u);
    __asm__ volatile("dsb sy":::"memory");
}

static __attribute__((noinline, optsize)) void pbam_fb_draw_char(uint32_t px, uint32_t py, char ch, uint32_t fg, uint32_t bg, uint32_t scale) {
    if (!g_pbam_fb_ptr) return;
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
    uint8_t idx = (ch >= 32 && ch < 128) ? (uint8_t)(ch - 32) : 0;
    for (uint32_t r = 0; r < 7; r++) {
        uint8_t bits = pbam_font5x7[idx][r];
        for (uint32_t c = 0; c < 5; c++) {
            uint32_t col = (bits & (1u << (4 - c))) ? fg : bg;
            for (uint32_t sy = 0; sy < scale; sy++) {
                uint32_t y = py + r * scale + sy;
                for (uint32_t sx = 0; sx < scale; sx++)
                    pbam_fb_putpx(px + c * scale + sx, y, col);
            }
        }
    }
}

static __attribute__((noinline, optsize)) void pbam_fb_puts_at(uint32_t row, const char *s, uint32_t fg) {
    if (!g_pbam_fb_console_en) return;
    pbam_fb_init_once();
    if (!g_pbam_fb_ptr || !s) return;
    uint32_t scale = 3;
    uint32_t py = row * 28;
    if (py + 26 >= 1520) return;
    for (uint32_t y = py; y < py + 26; y++)
        for (uint32_t x = 16; x < 704; x++)
            pbam_fb_putpx(x, y, 0x000c0c0cu);
    uint32_t px = 20;
    for (uint32_t i = 0; s[i] && px + 18 < 704; i++) {
        pbam_fb_draw_char(px, py, s[i], fg, 0x000c0c0cu, scale);
        px += 18;
    }
    __asm__ volatile("dsb sy":::"memory");
}

#endif /* PBAM_FB_CONSOLE_H */
