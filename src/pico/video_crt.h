// Video > Picture > CRT filter (Config::crt_filter), pico-speccy's: a tube's
// colours and its aperture grille, on top of Scanlines (which own the lines:
// the two together are a dot mask).
//   the colours  a curve a channel (a gamma nearer the tube's 2.4 than sRGB's
//                2.2), then P22-ish primaries (green towards yellow-green,
//                blue towards cyan, rows summing to 1: white stays white) and
//                a black lifted a little: three tables of 16 words, summed
//                a colour (MURR's colour mix; no 4096-entry map to keep)
//   the mask     how dark the output columns 1, 2 and 3 of each four are
//                (column 0 is full): levels 1..3 a soft profile over four
//                columns (phosphor stripes), 4..6 a two-column grille, which
//                beats harder against a display's own scaler
// The scanout does both: MURR's frank_video_set_colour_mix and frank_line_t.mask
// (video.c; host/sdl does the same sums for the PC's window).
#ifndef VIDEO_CRT_H
#define VIDEO_CRT_H
#include <math.h>
#include <stdint.h>

#define VIDEO_CRT_LEVELS 7   // 0 off, 1..3 soft / medium / strong, 4..6 grille soft / medium / hard

// The strength of the colour stage: levels 4..6 share the curves of 1..3.
static inline int video_crt_strength(int level) {
    return level <= 0 || level >= VIDEO_CRT_LEVELS ? 0 : level <= 3 ? level : level - 3;
}

// frank_line_t.mask of a level: 2 bits for each of the columns 1, 2, 3 -
// 0 full, 1 to 7/8, 2 to 3/4, 3 to 1/2 (pico-speccy's profiles in the steps a
// 4-bit channel has: 0.89 0.78 0.89 / 0.81 0.62 0.81 / 0.73 0.45 0.73, and
// 2/3, 0.58, 1/2 for the grille).
static inline uint8_t video_crt_mask_of(int level) {
    static const uint8_t k[VIDEO_CRT_LEVELS] = {
        0,
        1 | 2 << 2 | 1 << 4,   // soft:    7/8 3/4 7/8
        1 | 3 << 2 | 1 << 4,   // medium:  7/8 1/2 7/8
        2 | 3 << 2 | 2 << 4,   // strong:  3/4 1/2 3/4
        1 | 0 << 2 | 1 << 4,   // grille soft:   7/8  -  7/8
        2 | 0 << 2 | 2 << 4,   // grille medium: 3/4  -  3/4
        3 | 0 << 2 | 3 << 4,   // grille hard:   1/2  -  1/2
    };
    return level < 0 || level >= VIDEO_CRT_LEVELS ? 0 : k[level];
}

// Colour c (0x0RGB) in output column col (from the active area's left edge)
// under mask: each channel less its 1/8, 1/4 or 1/2 (MURR's frank_mask_colour).
static inline uint32_t video_crt_masked(uint32_t c, uint32_t mask, uint32_t col) {
    static const uint16_t part[4] = {0, 0x111, 0x333, 0x777};
    const uint32_t lvl = (col & 3u) ? (mask >> (2u * ((col & 3u) - 1u))) & 3u : 0u;
    return c - ((c >> (4u - lvl)) & part[lvl]);
}

// The colour mix of a level (its strength 1..3): mix[0..15] by the red nibble,
// [16..31] by the green, [32..47] by the blue; a word is what that input gives
// the outputs in 1/64 of a 4-bit step (red in bits 29:20, green 19:10, blue
// 9:0). The lift and the 32 that rounds ride in the red table.
static inline void video_crt_build_mix(int level, uint32_t *mix) {
    static const float g_exp[4] = { 1.00f, 1.15f, 1.30f, 1.45f };
    static const uint8_t lift[4] = { 0, 4, 8, 12 };   // of 255
    static const uint16_t phosphor[4][9] = {      // rows: R, G, B out of 256 of R, G, B in
        { 256, 0, 0,   0, 256, 0,   0, 0, 256 },
        { 245, 8, 3,   5, 248, 3,   3, 15, 238 },
        { 238, 15, 3,  10, 241, 5,  5, 26, 225 },
        { 230, 23, 3,  15, 233, 8,  8, 36, 212 },
    };
    const int st = video_crt_strength(level);
    const float span = 960.0f * (float)(255 - lift[st]) / 255.0f;   // 15 steps of 64, less the lift
    const uint32_t base = (uint32_t)(960.0f * (float)lift[st] / 255.0f + 32.5f);
    for (int j = 0; j < 3; j++)                   // the input channel
        for (int i = 0; i < 16; i++) {
            const float v = st ? powf((float)i / 15.0f, g_exp[st]) : (float)i / 15.0f;
            uint32_t w = 0;
            for (int k = 0; k < 3; k++)           // the output channel
                w = w << 10 | ((uint32_t)(v * span * (float)phosphor[st][3 * k + j] / 256.0f + 0.5f) + (j ? 0 : base));
            mix[16 * j + i] = w;
        }
}

// A colour through the mix (MURR's frank_colour_mix).
static inline uint32_t video_crt_mixed(const uint32_t *mix, uint32_t c) {
    const uint32_t s = mix[c >> 8 & 15u] + mix[16u + (c >> 4 & 15u)] + mix[32u + (c & 15u)];
    return (s >> 18 & 0xf00u) | (s >> 12 & 0x0f0u) | (s >> 6 & 0x00fu);
}
#endif
