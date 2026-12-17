// Picks the display output, as pico-speccy's graphics_init() does: the first two
// display pins are probed with board_test_pins(); a VGA resistor ladder ties them
// together through the monitor-side load the way an HDMI connector does not.
// The probe and both scanouts are MURR's (FRANK_VIDEO_OUT=auto: frank_video_probe,
// the board file's strict flag on ZERO2 / PICO_DV), and video_frank.c drives
// whichever the pins chose.
#include "video.h"
#include "board.h"
#include "frank/video.h"

static bool vga;
static int  vmode = VM_640x480_60, vhpos;
video_timing_t video_cur_timing;
video_window_t video_cur_window;
volatile uint8_t video_scanlines;
volatile uint8_t video_crt_mask;

// The mix first (MURR reads the tables at the call), then the mask.
void video_set_crt(int level) {
    static uint32_t mix[48];
    const int st = video_crt_strength(level);
    if (st) video_crt_build_mix(level, mix);
    frank_video_set_colour_mix(st ? mix : NULL);
    video_crt_mask = video_crt_mask_of(level);
}

void video_select(void) {
    vga = frank_video_probe() == FRANK_VIDEO_OUTPUT_VGA;
    frank_video_select_output(vga ? FRANK_VIDEO_OUTPUT_VGA : FRANK_VIDEO_OUTPUT_HDMI);
}

bool video_is_vga(void) { return vga; }

int video_out(void) {
#ifdef VIDEO_PIO
    return vga ? VIDEO_OUT_VGA : VIDEO_OUT_PIO;
#else
    return vga ? VIDEO_OUT_VGA : VIDEO_OUT_HSTX;
#endif
}

int video_set_mode(int vm, int mhz) {
    if (!video_mode_timing(vm, video_out(), mhz, &video_cur_timing)) {
        vm = VM_640x480_60;
        video_mode_timing(vm, video_out(), mhz, &video_cur_timing);
    }
    vmode = vm;
    video_mode_window(&video_cur_timing, vhpos, &video_cur_window);
    return vm;
}

int video_mode(void) { return vmode; }

void video_set_hpos(int hpos) {
    vhpos = hpos;
    video_window_t w;
    video_mode_window(&video_cur_timing, hpos, &w);
    video_cur_window.col = w.col;       // the only field a position moves
    extern void hdmi_window_changed(void);   // video_frank.c: the SDK's window follows (HDMI or VGA)
    hdmi_window_changed();
}

// MURR's scanout either way (video_frank.c)
void video_start(const amiga_row_t *framebuffer) { hdmi_start(framebuffer); }
uint32_t video_frames(void) { return hdmi_frames(); }
uint32_t video_lines(void) { return hdmi_lines(); }
uint32_t video_frame_lines(void) { return hdmi_frame_lines(); }
uint32_t video_late_lines(void) { return hdmi_late_lines(); }
uint32_t video_stalled_lines(void) { return hdmi_stalled_lines(); }
void video_core1_cycles(uint32_t *irq, uint32_t *enc) { hdmi_core1_cycles(irq, enc); }
