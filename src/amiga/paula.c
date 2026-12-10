// Paula audio: four 8-bit DMA channels, period/volume, block interrupts.
//
// Channels advance in colour clocks and are point-sampled twice per line
// (AMIGA_AUDIO_RATE = 31300 Hz).  Channel 0+3 go left, 1+2 right.  Each
// channel follows the hardware's DMA state machine closely enough for the
// usual double-buffered replay routines: when a block is (re)started the
// location/length registers are latched and AUDx is raised, which is the
// software's cue to write the next block's AUDxLC/AUDxLEN.
//
// Without DMA a channel plays "manually" (the HRM's states 0, 2, 3): an AUDxDAT
// write to an idle channel plays that word once and raises AUDx; one written
// meanwhile is taken at the word's end, otherwise the channel goes idle and
// holds its last byte (a DC level: silent).
//
// The output stage (amiga_set_audio_filter / _stereo_sep / _mute), in integers:
//   stereo separation  each side takes (100 - sep) / 2 % of the other (0: mono)
//   the filters        the A500's: a fixed RC low-pass at ~4.4 kHz (360 ohm,
//                      0.1 uF), always on, and the "LED" filter, a 12 dB/octave
//                      Butterworth at ~3.3 kHz switched by CIA-A PRA bit 1 (the
//                      power LED dims with it); the A1200's: the LED filter only
//                      (its fixed one is above what 31300 Hz carries)
//   the drive's noise  floppy_sound(), added after the filters (it is heard
//                      from the drive, not the audio output)
// Then the CD32's CD audio, unfiltered (Akiko's own path).
//
// Not modelled yet: ADKCON attach (volume/period modulation).
#include <string.h>
#include "amiga_int.h"

typedef struct {
    uint32_t lc, ptr;
    uint16_t len, cnt;       // words; 0 means 65536
    uint16_t per, vol, dat;
    int32_t  per_cnt;        // colour clocks left in the current sample
    bool     dma;            // DMA running
    bool     hi;             // next sample is the high byte of dat
    uint8_t  man;            // without DMA: 0 idle, 1 playing mbuf, 2 and AUDxDAT written since
    uint16_t mbuf;           // the word being played manually
    int8_t   sample;
} chan_t;

static chan_t ch[4];
static uint32_t audio_pos;

static inline bool dma_enabled(int i) {
    return (A.dmacon & DMAF_MASTER) && (A.dmacon & (DMAF_AUD0 << i));
}

static void block_start(chan_t *c, int i) {
    c->ptr = c->lc;
    c->cnt = c->len;
    amiga_set_intreq((uint16_t)(INTF_AUD0 << i));
}

static void fetch(chan_t *c, int i) {
    c->dat = chip_rw(c->ptr);
    c->ptr += 2;
    if (--c->cnt == 0) block_start(c, i);
}

void paula_dma_changed(void) {
    for (int i = 0; i < 4; i++) {
        chan_t *c = &ch[i];
        bool en = dma_enabled(i);
        if (en && !c->dma) {
            c->dma = true;
            c->man = 0;
            block_start(c, i);
            fetch(c, i);
            c->hi = true;
            c->per_cnt = 0;
        } else if (!en && c->dma) {
            c->dma = false;           // idle: the last sample is held
        }
    }
}

AMIGA_HOT static void advance(chan_t *c, int i, int cc) {
    int32_t per = c->per < 124 && c->dma ? 124 : c->per;
    if (!per) per = 65536;
    c->per_cnt -= cc;
    if (c->per_cnt > 0) return;
    if (!c->dma) {
        // At most a few turns: a word without a new AUDxDAT write ends idle.
        // Replay routines park the channels at AUDxPER = 1 with DMA off (Cannon
        // Fodder's loader music); counted period by period that was ~110 turns
        // per channel per half line.
        while (c->man && c->per_cnt <= 0) {
            if (!c->hi) {                               // the high byte's period ended
                c->sample = (int8_t)c->mbuf;
                c->hi = true;
            } else if (c->man == 2) {                   // the word written meanwhile
                c->mbuf = c->dat;
                c->man = 1;
                amiga_set_intreq((uint16_t)(INTF_AUD0 << i));
                c->sample = (int8_t)(c->mbuf >> 8);
                c->hi = false;
            } else {
                c->man = 0;                             // idle, holding the low byte
                break;
            }
            c->per_cnt += per;
        }
        return;
    }
    while (c->per_cnt <= 0) {
        c->per_cnt += per;
        if (c->hi) {
            c->sample = (int8_t)(c->dat >> 8);
            c->hi = false;
        } else {
            c->sample = (int8_t)c->dat;
            c->hi = true;
            if (c->dma) fetch(c, i);
        }
    }
}

// ---- the output stage (header comment) -------------------------------------------
static int32_t sep_q8 = 256;          // 256: the Amiga's hard left / right, 0: mono
static uint8_t filter;                // AMIGA_FILTER_*
static bool    muted;                 // amiga_set_audio_mute: zeros into the ring
static int32_t rc[2];                 // the A500's RC: its output, per side
static int32_t led_x[2][2], led_y[2][2];   // the LED filter's last inputs / outputs, per side

// Coefficients at AMIGA_AUDIO_RATE, Q14: the RC's 1 - exp(-2 pi fc / fs) at
// 4420 Hz; the LED filter's bilinear Butterworth (Q = 0.707) at 3275 Hz.
#define RC_A    9638
#define LED_B0  1192
#define LED_B1  2385
#define LED_A1  (-18112)
#define LED_A2  6497

void amiga_set_audio_filter(int type) {
    if (type < AMIGA_FILTER_AUTO || type > AMIGA_FILTER_OFF) type = AMIGA_FILTER_AUTO;
    filter = (uint8_t)type;
}
void amiga_set_stereo_sep(int percent) {
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    sep_q8 = percent * 256 / 100;
}
void amiga_set_audio_mute(bool on) { muted = on; }

// One side through the filters `f` picks (AMIGA_FILTER_A500 / _A1200); `led`: the
// LED filter is on.  The products stay within 32 bits for samples of +-32768.
AMIGA_HOT static int32_t filter_side(int s, int32_t x, int f, bool led) {
    if (f == AMIGA_FILTER_A500) {
        rc[s] += ((x - rc[s]) * RC_A) >> 14;
        x = rc[s];
    }
    if (led) {
        int32_t *px = led_x[s], *py = led_y[s];
        const int32_t y = (LED_B0 * (x + px[1]) + LED_B1 * px[0] - LED_A1 * py[0] - LED_A2 * py[1]) >> 14;
        px[1] = px[0]; px[0] = x;
        py[1] = py[0]; py[0] = y;
        x = y;
    }
    return x;
}

static inline int16_t clamp16(int32_t v) {
    return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

AMIGA_HOT void paula_half_line(void) {
    int32_t l = 0, r = 0;
    // 227 colour clocks per line: alternate 113 / 114.
    int cc = (audio_pos & 1) ? 114 : 113;
    for (int i = 0; i < 4; i++) {
        chan_t *c = &ch[i];
        if (c->dma || c->man) advance(c, i, cc);
        int v = c->vol > 64 ? 64 : c->vol;
        int32_t s = c->sample * v;              // -8192 .. 8128
        if (i == 0 || i == 3) l += s; else r += s;
    }
    l *= 2; r *= 2;
    if (sep_q8 != 256) {
        const int32_t a = 256 + sep_q8, b = 256 - sep_q8;
        const int32_t l2 = (l * a + r * b) >> 9;
        r = (r * a + l * b) >> 9;
        l = l2;
    }
    int f = filter;
    if (f == AMIGA_FILTER_AUTO) f = A.aga ? AMIGA_FILTER_A1200 : AMIGA_FILTER_A500;
    if (f != AMIGA_FILTER_OFF) {
        const bool led = cia_led();
        l = filter_side(0, l, f, led);
        r = filter_side(1, r, f, led);
    }
    const int32_t d = floppy_sound();
    l += d; r += d;
    if (A.cfg.akiko) akiko_audio(&l, &r);
    if (muted) l = r = 0;
    l = clamp16(l); r = clamp16(r);
    if (A.cfg.audio_ring) {
        uint32_t idx = (audio_pos & (A.cfg.audio_frames - 1)) * 2;
        A.cfg.audio_ring[idx]     = (int16_t)l;
        A.cfg.audio_ring[idx + 1] = (int16_t)r;
    }
    audio_pos++;
}

AMIGA_HOT uint32_t paula_audio_pos(void) { return audio_pos; }

AMIGA_HOT void paula_write(uint32_t reg, uint16_t v) {
    int i = (int)((reg - R_AUD0LCH) >> 4);
    if (i < 0 || i > 3) return;
    chan_t *c = &ch[i];
    switch (reg & 0xE) {
    case 0x0: c->lc = (c->lc & 0xFFFF) | ((uint32_t)(v & 0x1F) << 16); break;
    case 0x2: c->lc = (c->lc & 0xFFFF0000) | (v & 0xFFFE); break;
    case 0x4: c->len = v; break;
    case 0x6: c->per = v; break;
    case 0x8: c->vol = v & 0x7F; break;
    case 0xA:
        c->dat = v;
        if (c->dma) break;
        if (c->man) { c->man = 2; break; }              // taken at the word's end
        c->man = 1;
        c->mbuf = v;
        c->sample = (int8_t)(v >> 8);
        c->hi = false;
        c->per_cnt = c->per ? c->per : 65536;
        amiga_set_intreq((uint16_t)(INTF_AUD0 << i));
        break;
    default: break;
    }
}

// Snapshots: the channels.  audio_pos is the platform's ring position, not the
// Amiga's: it keeps counting.
void paula_state(st_t *s) {
    for (int i = 0; i < 4; i++) {
        chan_t *c = &ch[i];
        st_u32(s, &c->lc); st_u32(s, &c->ptr);
        st_u16(s, &c->len); st_u16(s, &c->cnt);
        st_u16(s, &c->per); st_u16(s, &c->vol); st_u16(s, &c->dat);
        st_u32(s, (uint32_t *)&c->per_cnt);
        st_bool(s, &c->dma); st_bool(s, &c->hi);
        st_u8(s, &c->man); st_u16(s, &c->mbuf);
        st_i8(s, &c->sample);
    }
}

void paula_reset(void) {
    memset(ch, 0, sizeof ch);
}
