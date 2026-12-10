// VGA output through one PIO state machine (`out pins, 8`) on the pins the HDMI
// connector uses on the same boards (VGA_BASE_PIN), after pico-speccy's
// drivers/vga-nextgen/vga.c:
//   - the pin byte is 2 bits per channel (R 5:4, G 3:2, B 1:0), HSYNC bit 6,
//     VSYNC bit 7, both active low
//   - two DMA channels: the data channel streams a line template into the PIO
//     and chains to a control channel, which loads the next template's address
//     and chains back; the control channel's IRQ (one per line) renders the line
//     after next into the template not being streamed
//   - timing: Video > Output > Mode (video_modes.c); 720x576 is pico-speccy's PIO VGA
//     twin of its 720x576@50 mode ([5]): 27 MHz, 880 x 614 (HS 48, BP 96, active
//     720, FP 16; VSYNC lines 580-586), 49.97 Hz.  Active lines come first in a
//     frame here, the HDMI back-ends put them last
//
// The Amiga framebuffer is 0x0RGB; the ladder has 2 bits a channel, the rest is
// an ordered dither (Video > Output > Colour, vga_set_colour):
//   Dither   Bayer 2x2 (vga.c's vga_bayer4): each lores pixel is a 2x2 block of
//            its own, 13 levels a channel
//   Dither 4x4  Bayer 4x4 over 2x2 lores pixels: 49 levels (every Amiga level
//            its own), a pattern twice as coarse
//   Checker  the 2x2 block's checkerboard only: 7 levels, no 1-in-4 dots
//   Solid    the nearest of the 4: 64 colours, no pattern
// The dithers mix in linear light (gamma 2.2), as the eye does: a 50/50 mix of
// DAC codes 0 and 1 is 0.24 of the way up in signal, not 0.17, so a mix by the
// signal made the dark shades too light.
// Each framebuffer pixel is two output pixels, each row two lines.  The 2x2
// modes look up one 16-bit output-pixel pair per colour and line parity (2 x
// 4096 x 2 B = 16 KB); 4x4 ORs a pair per R and per GB, by line mod 4 and
// column parity (4 KB, in the same space).  PWM sub-samples (pico-speccy's
// vga_pwm.h) do not help here: on its PIO VGA (m1p2) the monitor took one
// sample a pixel, not the mean of the four.
#include "video.h"
#include <math.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/pio.h"
#include "amiga.h"

#ifndef VGA_BASE_PIN
#define VGA_BASE_PIN 6
#endif

// The mode's timing (video_timing(), fixed while the scanout runs).
static uint32_t H_SYNC, H_BP, H_TOTAL;
static uint32_t V_ACTIVE, V_TOTAL, VS_FIRST, VS_LAST;
static uint32_t pace_lines;                // output lines per emulated frame (vga_frame_lines)
#define LINE_MAX   1108                    // the longest line: 800x600 @60 (42 MHz)

#define SYNC_IDLE  0xC0u                   // both syncs high (inactive)
#define BIT_HS     0x40u
#define BIT_VS     0x80u

#define VPIO       pio0

static const amiga_row_t *fb;
typedef struct {
    union {
        uint16_t pair[2][4096];            // 2x2: [line parity][0x0RGB] -> two pin bytes
        struct {                           // 4x4: [line mod 4][column parity] -> two pin bytes
            uint16_t gb[4][2][256];        //   by 0xGB (with the sync bits)
            uint16_t r[4][2][16];          //   by R (with the sync bits)
        } q;
    };
    uint8_t  tmpl[4][LINE_MAX] __attribute__((aligned(4)));   // blank, vsync, active x2
    uint8_t  lut[4][64];                   // the row's palette as pin bytes: [output column mod 4][index]
} vga_mem_t;
// 22 KB: on the PIO HDMI boards it is that scanout's entry window (hdmi_spare()),
// which lies idle with VGA on the pins.
#ifdef VIDEO_PIO
static vga_mem_t *m;
#else
static vga_mem_t vga_mem;
static vga_mem_t *const m = &vga_mem;
#endif
static uint8_t *tmpl_ptr[4];
static int      dma_data, dma_ctrl;
static uint32_t line;                      // line whose template the ctrl channel just loaded
static volatile uint32_t frames;
static volatile uint32_t lines;            // line advances (line = lines mod V_TOTAL)
static volatile uint32_t late;             // IRQs that ended after the next line began

static uint8_t colour_mode;                 // VGA_COLOUR_*
static bool    started;

// Bayer thresholds: a channel takes the code above `lo` where its count n is
// above the threshold.  M2 is vga.c's vga_bayer4 fill order.
static const uint8_t M2[2][2] = { { 0, 2 }, { 3, 1 } };
static const uint8_t M4[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

// A 4-bit channel value as the code below it and how many of the matrix's
// positions (n of 4, or of 16 in 4x4) take the code above, the mix's light
// nearest the value's.
static uint8_t lv_lo[16], lv_n[16];
static void channel_levels(void) {
    const int steps = colour_mode == VGA_COLOUR_DITHER4 ? 16 : colour_mode == VGA_COLOUR_CHECKER ? 2 : 4;
    for (int v = 0; v < 16; v++) {
        int lo = v / 5, n = 0;
        if (colour_mode == VGA_COLOUR_SOLID) {
            lo = (v * 3 + 7) / 15;         // the nearest code by the signal
        } else if (lo < 3) {
            const float t = powf(v / 15.0f, 2.2f);
            const float l0 = powf(lo / 3.0f, 2.2f), l1 = powf((lo + 1) / 3.0f, 2.2f);
            n = (int)((t - l0) / (l1 - l0) * steps + 0.5f);
            if (n >= steps) { lo++; n = 0; }
            if (colour_mode == VGA_COLOUR_CHECKER) n *= 2;   // 0 or 2 of M2's 4
        }
        lv_lo[v] = (uint8_t)lo;
        lv_n[v] = (uint8_t)n;
    }
}
// The pin bits of channel value v at a matrix threshold.
static inline uint8_t chan(int v, int th) { return (uint8_t)(lv_lo[v] + (lv_n[v] > th)); }

static void build_pairs(void) {
    channel_levels();
    if (colour_mode == VGA_COLOUR_DITHER4) {
        for (int y = 0; y < 4; y++)
            for (int cp = 0; cp < 2; cp++) {
                const uint8_t *th = M4[y] + 2 * cp;    // output columns 2cp, 2cp + 1
                for (int gb = 0; gb < 256; gb++) {
                    const int g = gb >> 4, b = gb & 15;
                    const uint8_t p0 = (uint8_t)(SYNC_IDLE | chan(g, th[0]) << 2 | chan(b, th[0]));
                    const uint8_t p1 = (uint8_t)(SYNC_IDLE | chan(g, th[1]) << 2 | chan(b, th[1]));
                    m->q.gb[y][cp][gb] = (uint16_t)(p0 | p1 << 8);
                }
                for (int r = 0; r < 16; r++)
                    m->q.r[y][cp][r] = (uint16_t)((SYNC_IDLE | chan(r, th[0]) << 4) |
                                                  (SYNC_IDLE | chan(r, th[1]) << 4) << 8);
            }
        return;
    }
    for (int y = 0; y < 2; y++)
        for (int c = 0; c < 4096; c++) {
            const int r = c >> 8, g = (c >> 4) & 15, b = c & 15;
            const int t0 = M2[y][0], t1 = M2[y][1];
            const uint8_t p0 = (uint8_t)(SYNC_IDLE | chan(r, t0) << 4 | chan(g, t0) << 2 | chan(b, t0));
            const uint8_t p1 = (uint8_t)(SYNC_IDLE | chan(r, t1) << 4 | chan(g, t1) << 2 | chan(b, t1));
            m->pair[y][c] = (uint16_t)(p0 | p1 << 8);
        }
}

// Live: the scanout reads the tables as they are rewritten (a frame or so of
// mixed colours); hires rows take them per line through m->lut.
void vga_set_colour(int mode) {
    if (mode < 0 || mode > VGA_COLOUR_DITHER4) mode = VGA_COLOUR_DITHER;
    if ((uint8_t)mode == colour_mode) return;
    colour_mode = (uint8_t)mode;
    if (started) build_pairs();
}

static void build_tables(void) {
    build_pairs();
    for (int t = 0; t < 4; t++) {
        const uint8_t idle = (t == 1) ? (SYNC_IDLE & ~BIT_VS) : SYNC_IDLE;
        memset(m->tmpl[t], idle, H_TOTAL);
        memset(m->tmpl[t], idle & ~BIT_HS, H_SYNC);
        tmpl_ptr[t] = m->tmpl[t];
    }
}

// The framebuffer row output line `l` shows (the window's), or -1: black.
static inline int __not_in_flash_func(fb_out)(uint32_t l) {
    const video_window_t *w = video_window();
    const int out = (int)l - w->y;
    return out >= 0 && out < 2 * w->rows ? out : -1;
}

// Fill template `t` with the picture for output line `l` (the window's rows;
// the black either side of it is never written).
static void __not_in_flash_func(render)(int t, uint32_t l) {
    const video_window_t *w = video_window();
    const int out = fb_out(l);
    const amiga_row_t *row = &fb[w->row + (out >> 1)];
    const bool d4 = colour_mode == VGA_COLOUR_DITHER4;
    const uint16_t *pal = m->pair[out & 1];
    const int lp = out & 3;                // 4x4: the line's matrix row
    uint16_t *dst = (uint16_t *)(m->tmpl[t] + H_SYNC + H_BP + w->x);
    // Video > Picture > Scanlines: the row's second line darker, then dithered.
    const int scan = (out & 1) && row->mode != AMIGA_ROW_LACE4 ? video_scanlines : VIDEO_SCAN_OFF;
    if (row->mode == AMIGA_ROW_DIRECT) {
        const uint16_t *src = row->px.rgb + w->col;
        if (d4) {
            const uint16_t *g0 = m->q.gb[lp][0], *g1 = m->q.gb[lp][1];
            const uint16_t *r0 = m->q.r[lp][0], *r1 = m->q.r[lp][1];
            for (int x = 0; x < w->cols; x += 2) {
                const uint32_t c0 = video_dim(src[x], scan), c1 = video_dim(src[x + 1], scan);
                dst[x]     = g0[c0 & 0xFF] | r0[(c0 >> 8) & 15];
                dst[x + 1] = g1[c1 & 0xFF] | r1[(c1 >> 8) & 15];
            }
            return;
        }
        if (scan) {
            for (int x = 0; x < w->cols; x += 2) {
                dst[x]     = pal[video_dim(src[x], scan) & 0xFFF];
                dst[x + 1] = pal[video_dim(src[x + 1], scan) & 0xFFF];
            }
            return;
        }
        for (int x = 0; x < w->cols; x += 2) {
            dst[x]     = pal[src[x] & 0xFFF];
            dst[x + 1] = pal[src[x + 1] & 0xFFF];
        }
        return;
    }
    // Hires / interlace: one pin byte per output pixel, from the 2x2 Bayer
    // pair of that pixel's colour (even columns take its low byte, odd its high).
    // The row's palette goes through the pair table once, into a byte per index
    // and column parity, so a pixel is one byte lookup: at 252 MHz a line is
    // ~8200 cycles, and expanding through amiga_fb_line() and then the pair
    // table took more than that - the IRQs that piled up behind it were lost,
    // and with them the line count the sync templates follow.
    // 4x4 has a byte per output column mod 4 (lut[0..3]); 2x2 one per column
    // parity, its columns 2 and 3 the same as 0 and 1.
    uint8_t *d8 = m->tmpl[t] + H_SYNC + H_BP + w->x;
    uint8_t *l0 = m->lut[0], *l1 = m->lut[1], *l2 = d4 ? m->lut[2] : l0, *l3 = d4 ? m->lut[3] : l1;
    const int n = 2 * w->cols;             // output pixels, from column 2 * w->col
    const bool lace = row->mode == AMIGA_ROW_LACE4;
    const uint16_t *rp = lace ? row->pal + 16 * (out & 1) : row->pal;
    const int ncol = lace ? 16 : 64;
    if (d4) {
        const uint16_t *g0 = m->q.gb[lp][0], *g1 = m->q.gb[lp][1];
        const uint16_t *r0 = m->q.r[lp][0], *r1 = m->q.r[lp][1];
        for (int i = 0; i < ncol; i++) {
            const uint32_t c = video_dim(rp[i], scan);
            const uint32_t a = g0[c & 0xFF] | r0[(c >> 8) & 15], b = g1[c & 0xFF] | r1[(c >> 8) & 15];
            l0[i] = (uint8_t)a; l1[i] = (uint8_t)(a >> 8); l2[i] = (uint8_t)b; l3[i] = (uint8_t)(b >> 8);
        }
    } else {
        for (int i = 0; i < ncol; i++) {
            const uint16_t p = pal[video_dim(rp[i], scan) & 0xFFF];
            l0[i] = (uint8_t)p; l1[i] = (uint8_t)(p >> 8);
        }
    }
    if (lace) {
        const uint8_t *src = row->px.nib[out & 1] + w->col;   // pixel 2c = high nibble of byte c
        for (int x = 0; x < n; x += 2) {
            const uint8_t b = src[x >> 1];
            d8[x]     = (x & 2 ? l2 : l0)[b >> 4];
            d8[x + 1] = (x & 2 ? l3 : l1)[b & 15];
        }
        return;
    }
    const uint8_t *src = row->px.idx + 2 * w->col;   // AMIGA_ROW_IDX8
    uint32_t *d32 = (uint32_t *)d8;
    if (((uintptr_t)d8 & 3) == 0 && (n & 3) == 0) {
        for (int x = 0; x < n; x += 4)
            d32[x >> 2] = (uint32_t)l0[src[x] & 63] | (uint32_t)l1[src[x + 1] & 63] << 8 |
                          (uint32_t)l2[src[x + 2] & 63] << 16 | (uint32_t)l3[src[x + 3] & 63] << 24;
    } else {
        for (int x = 0; x < n; x += 2) {
            d8[x]     = (x & 2 ? l2 : l0)[src[x] & 63];
            d8[x + 1] = (x & 2 ? l3 : l1)[src[x + 1] & 63];
        }
    }
}

static void __not_in_flash_func(dma_irq)(void) {
    dma_hw->ints0 = 1u << dma_ctrl;
    // The ctrl channel has just started line `line`; queue line + 1.
    lines++;
    if (++line == V_TOTAL) { line = 0; frames++; }
    const uint32_t next = line + 1 == V_TOTAL ? 0 : line + 1;
    int t;
    if (next < V_ACTIVE && fb_out(next) >= 0) {
        t = 2 + (next & 1);
        render(t, next);
    } else {
        t = (next >= VS_FIRST && next <= VS_LAST) ? 1 : 0;
    }
    dma_channel_set_read_addr(dma_ctrl, &tmpl_ptr[t], false);
    // The next line has begun already: one more and an IRQ is lost, the line
    // count slips and the sync with it (the PERF line's "late").
    if (dma_hw->intr & (1u << dma_ctrl)) late++;
}

void vga_start(const amiga_row_t *framebuffer) {
    fb = framebuffer;
    const video_timing_t *vt = video_timing();
    H_SYNC = vt->h_sync; H_BP = vt->h_bp;
    H_TOTAL = vt->h_fp + vt->h_sync + vt->h_bp + vt->h_active;
    V_ACTIVE = vt->v_active;
    V_TOTAL = vt->v_fp + vt->v_sync + vt->v_bp + vt->v_active;
    VS_FIRST = V_ACTIVE + vt->v_fp;
    VS_LAST = VS_FIRST + vt->v_sync - 1;
    // A 50 Hz mode paces the emulation by its frames; another by the 20 ms of a
    // PAL frame in its lines.
    pace_lines = vt->hz == 50 ? V_TOTAL : vt->pixel_hz / H_TOTAL / 50;
#ifdef VIDEO_PIO
    m = hdmi_spare(sizeof *m);
    if (!m) panic("VGA: no memory");
#endif
    build_tables();
    started = true;
    if (fb_out(0) >= 0) render(2, 0);

#if VGA_BASE_PIN >= 32
    pio_set_gpio_base(VPIO, 16);           // ZERO2: display on GPIO 32-39
#endif
    static const uint16_t prog_instr[] = { 0x6008 };   // out pins, 8
    static const struct pio_program prog = { .instructions = prog_instr, .length = 1, .origin = -1 };
    const uint offset = pio_add_program(VPIO, &prog);
    const uint sm = (uint)pio_claim_unused_sm(VPIO, true);
    for (int i = 0; i < 8; i++) {
        pio_gpio_init(VPIO, VGA_BASE_PIN + i);
        gpio_set_slew_rate(VGA_BASE_PIN + i, GPIO_SLEW_RATE_FAST);
    }
    pio_sm_set_consecutive_pindirs(VPIO, sm, VGA_BASE_PIN, 8, true);
    pio_sm_config c = pio_get_default_sm_config();
    sm_config_set_wrap(&c, offset, offset);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
    sm_config_set_out_shift(&c, true, true, 32);
    sm_config_set_out_pins(&c, VGA_BASE_PIN, 8);
    // The divider in 1/256 steps, rounded to a step that makes a line a whole
    // number of clk_sys cycles (as pico-speccy's 1/16 does for its 880): a
    // fractional divider stretches some pixels by a cycle, and unless the pattern
    // starts each line at the same place it wanders down the screen in waves
    // (27 MHz at 252: 9.33 -> 9.3125, 27.06 MHz).
    {
        const uint32_t step = 256u / (1u << (__builtin_ctz(H_TOTAL) < 8 ? __builtin_ctz(H_TOTAL) : 8));
        const uint64_t d256 = ((uint64_t)clock_get_hz(clk_sys) * 256u + vt->pixel_hz / 2) / vt->pixel_hz;
        const uint32_t q = (uint32_t)((d256 + step / 2) / step * step);
        sm_config_set_clkdiv_int_frac8(&c, q >> 8, (uint8_t)(q & 0xFF));
    }
    pio_sm_init(VPIO, sm, offset, &c);
    pio_sm_set_enabled(VPIO, sm, true);

    dma_data = dma_claim_unused_channel(true);
    dma_ctrl = dma_claim_unused_channel(true);
    dma_channel_config d = dma_channel_get_default_config(dma_data);
    channel_config_set_transfer_data_size(&d, DMA_SIZE_32);
    channel_config_set_read_increment(&d, true);
    channel_config_set_write_increment(&d, false);
    channel_config_set_dreq(&d, pio_get_dreq(VPIO, sm, true));
    channel_config_set_chain_to(&d, dma_ctrl);
    dma_channel_configure(dma_data, &d, &VPIO->txf[sm], m->tmpl[2], H_TOTAL / 4, false);

    dma_channel_config k = dma_channel_get_default_config(dma_ctrl);
    channel_config_set_transfer_data_size(&k, DMA_SIZE_32);
    channel_config_set_read_increment(&k, false);
    channel_config_set_write_increment(&k, false);
    channel_config_set_chain_to(&k, dma_data);
    // Line 0 streams first (started below); the ctrl channel then loads line 1.
    const int t1 = fb_out(1) >= 0 ? 3 : 0;
    if (t1 == 3) render(3, 1);
    // Line 0's template: the picture's, or the black one when the window starts lower.
    if (fb_out(0) < 0) dma_channel_set_read_addr(dma_data, m->tmpl[0], false);
    dma_channel_configure(dma_ctrl, &k, &dma_hw->ch[dma_data].read_addr, &tmpl_ptr[t1], 1, false);
    line = 0;

    irq_set_exclusive_handler(DMA_IRQ_0, dma_irq);
    dma_channel_set_irq0_enabled(dma_ctrl, true);
    irq_set_enabled(DMA_IRQ_0, true);
    dma_start_channel_mask(1u << dma_data);
}

uint32_t vga_frames(void) { return frames; }
// Framebuffer row 0 is on line y of the window (0 at 720x576 and 640x480).
uint32_t vga_lines(void) { return lines - (uint32_t)video_window()->y; }
uint32_t vga_frame_lines(void) { return pace_lines; }
uint32_t vga_late_lines(void) { return late; }
