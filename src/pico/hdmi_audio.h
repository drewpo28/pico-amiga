// HDMI audio: audio_out.c's stream into MURR's HDMI audio ring (video_frank.c
// upsamples it to 48 kHz; the data islands are the SDK's).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// One output sample at AMIGA_AUDIO_RATE, volume applied: audio_out.c's tick
// (core 0) calls it for every sample it plays.
void hdmi_audio_push(int16_t l, int16_t r);

// Audio on/off (the link stays HDMI either way).
void hdmi_audio_set_enabled(bool on);

// Running totals of frames dropped on a full ring and of frames the output wanted
// and the ring did not hold; the lowest ring depth since the last call.
void hdmi_audio_counts(uint32_t *full, uint32_t *starve, uint32_t *min_depth);

#ifdef __cplusplus
}
#endif
