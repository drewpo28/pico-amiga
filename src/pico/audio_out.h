// The core's audio ring to MURR's sound: PWM, I2S, the PCM5122 board or HDMI
// (audio_out.c).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ZERO2: is the PCM5122 board fitted?  Probed once over I2C and kept; call it
// before the PS/2 keyboard starts, which shares the pins (input_init).
bool audio_out_pcm5122_present(void);
// Pick the output and start playing `ring` (interleaved stereo int16, `frames` a
// power of two, written at AMIGA_AUDIO_RATE).  `mode`: 0 auto (PCM5122, else an
// I2S DAC found on the pins, else PWM), 1 PWM, 2 I2S, 3 HDMI (48 kHz).
void audio_out_start(const int16_t *ring, uint32_t frames, int mode);
// Output volume, Q8: 256 = full scale, 0 = silent; every output.
void audio_set_volume(int q8);
extern volatile int16_t audio_volume_q8;
const char *audio_out_name(void);   // "PWM", "I2S", "PCM5122", "HDMI", "none"
// clk_sys cycles spent in the pump's interrupt so far (the profiler's clock,
// board_cycles; wraps).
uint32_t audio_out_isr_cycles(void);
// Running totals: frames held on an empty Paula ring, frames jumped over.
void     audio_out_counts(uint32_t *hold, uint32_t *skip);
// Running totals of frames MURR's ring had no room for and of pump runs that
// found it empty; its lowest depth since the last call.
void     audio_out_ring_counts(uint32_t *full, uint32_t *starve, uint32_t *min_depth);

#ifdef __cplusplus
}
#endif
