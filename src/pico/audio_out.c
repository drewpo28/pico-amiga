// Audio output: the core's Paula ring to MURR's sound (frank/audio.h): PWM, an
// I2S DAC, the PCM5122 board (ZERO2) or HDMI, one of them, picked at boot
// (Audio > Output, applied after a reboot).
//
// MURR plays from its own ring by DMA (I2S and PWM, FRANK_AUDIO_DMA_FRAMES a
// block) or from the scanout (HDMI). A pump on a 1 ms hardware alarm (core 0, a
// RAM-resident ISR: an SDK repeating timer runs its alarm pool from flash) keeps
// that ring PUMP_DEPTH frames deep: it reads the Paula ring through audio_reader.h
// (the emulator fills it a frame at a time, paced by the display, and the reader
// steers its rate about the ring's fill), at the output's rate - AMIGA_AUDIO_RATE
// on PWM and I2S, 48 kHz on HDMI - and applies the volume (Q8) and I2S's level.
// It replaced a tick at every sample (31300 interrupts a second).
#include "audio_out.h"
#include "pico/stdlib.h"
#include "hardware/irq.h"
#include "hardware/timer.h"
#include "amiga.h"
#include "board.h"
#include "audio_reader.h"
#include "frank/audio.h"

volatile int16_t audio_volume_q8 = 256;

void audio_set_volume(int q8) { audio_volume_q8 = (int16_t)(q8 < 0 ? 0 : q8 > 256 ? 256 : q8); }

#define HDMI_RATE   48000u
#define PUMP_US     1000u
// Frames kept in MURR's ring (FRANK_AUDIO_RING, 512): two DMA blocks (I2S and
// PWM take FRANK_AUDIO_DMA_FRAMES at once, 64) - 4 ms at 31300 Hz, 2.7 ms at 48 kHz.
#define PUMP_DEPTH  (2u * FRANK_AUDIO_DMA_FRAMES)
#define PUMP_CHUNK  32u

static const char *out_name = "none";
static bool half;                 // I2S DACs: half scale

static const int16_t *ring;
static uint32_t ring_frames;
static au_reader_t reader;

static int      pump_alarm = -1;
static uint32_t pump_target;
static uint32_t isr_cycles;
static uint32_t pump_full, pump_starve, pump_min = ~0u;

uint32_t audio_out_isr_cycles(void) { return isr_cycles; }
// Pump runs on an empty Paula ring (the last frame held) and frames jumped over.
void audio_out_counts(uint32_t *hold, uint32_t *skip) { *hold = reader.held; *skip = reader.skipped; }

void audio_out_ring_counts(uint32_t *full, uint32_t *starve, uint32_t *min_depth) {
    *full = pump_full;
    *starve = pump_starve;
    *min_depth = pump_min == ~0u ? 0 : pump_min;
    pump_min = ~0u;
}

static void __not_in_flash_func(pump)(void) {
    const unsigned room = frank_audio_free();
    const unsigned depth = room < FRANK_AUDIO_RING ? FRANK_AUDIO_RING - room : 0;
    if (depth < pump_min) pump_min = depth;
    if (!depth) pump_starve++;
    unsigned n = depth < PUMP_DEPTH ? PUMP_DEPTH - depth : 0;
    const int32_t vol = audio_volume_q8;
    const int shift = half ? 9 : 8;
    uint32_t buf[PUMP_CHUNK];
    while (n) {
        const unsigned c = n < PUMP_CHUNK ? n : PUMP_CHUNK;
        for (unsigned i = 0; i < c; i++) {
            au_reader_next(&reader, ring, ring_frames, amiga_audio_write_pos());
            const int32_t l = (reader.l * vol) >> shift, r = (reader.r * vol) >> shift;
            buf[i] = (uint16_t)l | (uint32_t)(uint16_t)r << 16;
        }
        const unsigned put = frank_audio_write(buf, c);
        if (put < c) { pump_full += c - put; break; }
        n -= c;
    }
}

static void __not_in_flash_func(pump_isr)(void) {
    const uint32_t c0 = board_cycles();
    const uint32_t bit = 1u << pump_alarm;
    timer_hw->intr = bit;
    hw_clear_bits(&timer_hw->intf, bit);
    pump_target += PUMP_US;
    // An alarm fires only on an exact match: after a long IRQ-off stretch the
    // next one starts from now, and this run fills what the stretch used.
    if ((int32_t)(pump_target - timer_hw->timerawl) <= 0) pump_target = timer_hw->timerawl + PUMP_US;
    timer_hw->alarm[pump_alarm] = pump_target;
    pump();
    isr_cycles += board_cycles() - c0;
}

// ZERO2: the PCM5122 board on the Pi header, probed once (MURR keeps the
// answer) before the PS/2 keyboard takes its I2C pins (input_init).
bool audio_out_pcm5122_present(void) {
#ifdef PCM5122_I2S_DATA
    return frank_audio_available(FRANK_AUDIO_HAT);
#else
    return false;
#endif
}

void audio_out_start(const int16_t *audio_ring, uint32_t frames, int mode) {
    ring = audio_ring;
    ring_frames = frames;

    // Our I2S and PWM pins: the board file's, moved on a WS module (GPIO 26-28 on 40-42).
    const bool have_i2s = I2S_BCK_PIO != I2S_LCK_PIO && I2S_LCK_PIO != I2S_DATA_PIO && I2S_BCK_PIO != I2S_DATA_PIO;
    frank_audio_set_pins(have_i2s ? I2S_DATA_PIO : -1, have_i2s ? I2S_BCK_PIO : -1, have_i2s ? I2S_LCK_PIO : -1,
                         PWM_PIN1, PWM_PIN0);

    // Auto: the PCM5122 board if it is fitted, else an I2S DAC found on the pins,
    // else PWM (MURR's probe); I2S: the PCM5122 board too, if fitted.
    frank_audio_out_t out = mode == 1 ? FRANK_AUDIO_PWM : mode == 2 ? FRANK_AUDIO_I2S : mode == 3 ? FRANK_AUDIO_HDMI
                                                                                                   : FRANK_AUDIO_AUTO;
    if (mode == 2 && audio_out_pcm5122_present()) out = FRANK_AUDIO_HAT;
    if (mode == 2 && !have_i2s && out != FRANK_AUDIO_HAT) out = FRANK_AUDIO_PWM;   // the board has none
    uint32_t rate = out == FRANK_AUDIO_HDMI ? HDMI_RATE : AMIGA_AUDIO_RATE;
    int got = frank_audio_init(out, rate);
    if (got < 0 && out != FRANK_AUDIO_PWM) {
        rate = AMIGA_AUDIO_RATE;
        got = frank_audio_switch(FRANK_AUDIO_PWM, rate);
    }
    switch (got) {
    case FRANK_AUDIO_I2S: out_name = "I2S"; half = true; break;
    case FRANK_AUDIO_HAT: out_name = "PCM5122"; half = true; break;
    case FRANK_AUDIO_PWM: out_name = "PWM"; break;
    case FRANK_AUDIO_HDMI: out_name = "HDMI"; break;
    default: out_name = "none"; return;
    }
    // Half scale on a DAC: Minimig's (MiSTer's) level; the DAC's 2.1 Vrms line out
    // at Paula's full scale was far louder than PWM and HDMI.

    au_reader_start(&reader, amiga_audio_write_pos());
    au_reader_rate(&reader, rate);
    pump();                                                // the ring full before the alarm runs
    pump_alarm = hardware_alarm_claim_unused(true);
    const uint irq = hardware_alarm_get_irq_num(pump_alarm);
    irq_set_exclusive_handler(irq, pump_isr);
    irq_set_enabled(irq, true);
    pump_target = timer_hw->timerawl + PUMP_US;
    const uint32_t bit = 1u << pump_alarm;
    timer_hw->intr = bit;
    hw_set_bits(&timer_hw->inte, bit);
    timer_hw->alarm[pump_alarm] = pump_target;
}

const char *audio_out_name(void) { return out_name; }
