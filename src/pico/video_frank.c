// HDMI and VGA through MURR's video driver (external/murr: drivers/video with its
// line builder; docs/migrations/video-v2.md there): the HSTX scanout psx_video on the
// HSTX boards, the LUT back-end (FRANK_HDMI_BACKEND=lut) on
// the PIO boards, where core 1's loop (main.c) pumps its line builder between the
// renderer's steps and its entry window is the .hdmi_lut section (src/pico/ld).
//
// The framebuffer rows (amiga.h) go out as frank_line_t lines from the scanout's
// line IRQ (amiga_lines): a DIRECT row is 360 RGB444 pixels doubled, an IDX8 row
// 720 PAL8 pixels on the row's palette, a LACE4 row its two PAL4 field lines on
// the palette's two halves; Video > Picture > Scanlines is the line's DIM flag,
// CRT filter the line's mask and the SDK's colour mix (video.c: video_set_crt).
// Video > Output > Mode is a mode of the SDK's catalogue (vm_to_frank), the
// window video_mode_window()'s in the SDK's terms, the pacing the SDK's line
// counter.  The sound, when Audio > Output is HDMI, is MURR's frank_audio at
// 48 kHz, fed by audio_out.c; any other output leaves the link DVI.
// The HDMI pins are the SDK board header's (the platform is the SDK's too: main.c).
// VGA on the same pins is the SDK's too (FRANK_VIDEO_OUT=auto: vga_scan on PIO, the
// catalogue's VGA rows, the same lines; video.c's probe picks): no HDMI sound then.
#include "video.h"
#include <string.h>
#include "pico.h"
#include "hardware/sync.h"
#include "amiga.h"
#include "ui/ui.h"
#include "board.h"
#include "frank/video.h"

static const amiga_row_t *fb;

// ---- lines ----------------------------------------------------------------------
static void __not_in_flash_func(amiga_lines)(uint32_t row, uint32_t sub, frank_line_t *o) {
    if (row >= AMIGA_FB_H) { o->px = NULL; return; }
    const amiga_row_t *r = &fb[row];
    o->mask = video_crt_mask;    // Video > Picture > CRT filter: every line, the fields too
    switch (r->mode) {
    case AMIGA_ROW_IDX8:
        o->px = r->px.idx; o->pal = r->pal; o->w = AMIGA_OUT_W;
        o->fmt = FRANK_PX_PAL8; o->xscale = 1;
        o->pal_n = 64;           // VGA turns only these into pin bytes, each line
        break;
    case AMIGA_ROW_LACE4:        // each field its own line: never dimmed
        o->px = r->px.nib[sub]; o->pal = r->pal + 16 * sub; o->w = AMIGA_OUT_W;
        o->fmt = FRANK_PX_PAL4; o->xscale = 1;
        return;
    default:
        o->px = r->px.rgb; o->w = AMIGA_FB_W;
        o->fmt = FRANK_PX_RGB444; o->xscale = 2;
        break;
    }
    if (sub) {
        const int s = video_scanlines;
        o->flags = s == VIDEO_SCAN_DARK ? FRANK_LINE_DIM2 : s == VIDEO_SCAN_LIGHT ? FRANK_LINE_DIM : 0;
    }
}

// ---- the mode and the window ----------------------------------------------------
static int vm_to_frank(int vm) {
    switch (vm) {
    case VM_640x480_60: return FRANK_MODE_640x480_60;
    case VM_720x480_60: return FRANK_MODE_720x480_60;
    case VM_720x576_50: return FRANK_MODE_720x576_50;
    case VM_800x600_X2: return FRANK_MODE_800x600_50;
    case VM_800x600_60: return FRANK_MODE_800x600_60;
    default:            return FRANK_MODE_NONE;
    }
}

// video_cur_window (video_modes.c: framebuffer columns and rows) in the SDK's terms
// (output pixels, lines, a yscale of 2).
static void apply_window(void) {
    const video_window_t *w = video_window();
    frank_window_t fw;
    memset(&fw, 0, sizeof fw);
    fw.x = (int16_t)w->x;
    fw.y = (int16_t)w->y;
    fw.w = (int16_t)(2 * w->cols);
    fw.h = (int16_t)(2 * w->rows);
    fw.src_x = (int16_t)(2 * w->col);
    fw.src_y = (int16_t)w->row;
    fw.yscale = 2;
    fw.border = 0;
    frank_video_set_window(&fw);
}

// video.c's video_set_hpos (Video > Picture > Position, from the menu on core 0)
// moved the window's column.
void hdmi_window_changed(void) {
    if (fb) apply_window();
}

// ---- the back-end (video.h) -----------------------------------------------------
void hdmi_start(const amiga_row_t *framebuffer) {
    fb = framebuffer;
    frank_video_init();                        // claims its DMA channels (main.c leaves 0 and 1)
    // HDMI with its data islands only when the sound goes there (frank_audio_init,
    // audio_out.c, sets it again): the link starts as it will stay.
    frank_video_set_dvi(settings_audio_out() != 3);
#ifdef VIDEO_PIO
    // Video > Output > Capture card mode (the LUT's colour snap): read once, at boot.
    frank_video_set_colour_snap(settings_hdmi_capture());
#endif
    frank_video_set_line_callback(amiga_lines);
    // The mode: the catalogue's row at the running clk_sys (the same numbers as
    // video_modes.c's, bar a line in 720x480), else 640x480@60 as video.c does.
    int m = vm_to_frank(video_mode());
    if (m == FRANK_MODE_NONE || !frank_video_select_mode(m)) {
        m = FRANK_MODE_640x480_60;
        frank_video_select_mode(m);
    }
    // The running row back into video_cur_timing: main.c paces by its lines.
    const frank_timing_t *t = frank_video_cur_timing();
    video_cur_timing.pixel_hz = t->pixel_hz;
    video_cur_timing.h_active = t->h_active; video_cur_timing.h_fp = t->h_fp;
    video_cur_timing.h_sync = t->h_sync;     video_cur_timing.h_bp = t->h_bp;
    video_cur_timing.v_active = t->v_active; video_cur_timing.v_fp = t->v_fp;
    video_cur_timing.v_sync = t->v_sync;     video_cur_timing.v_bp = t->v_bp;
    video_cur_timing.hz = t->hz;
    apply_window();
    frank_video_start();                       // the line IRQ on this core
}

uint32_t hdmi_frames(void) { return frank_video_frame_count(); }
uint32_t __not_in_flash_func(hdmi_lines)(void) { return frank_video_lines(); }
uint32_t hdmi_frame_lines(void) { return frank_video_frame_lines(); }
uint32_t hdmi_late_lines(void) { return frank_video_late_lines(); }
uint32_t hdmi_stalled_lines(void) { return frank_video_stalled_lines(); }
// The LUT's line builds on core 1 (the SDK counts them in microseconds); the
// line IRQ's share is not counted, and HSTX builds in its IRQ: 0 there.
void hdmi_core1_cycles(uint32_t *irq, uint32_t *enc) {
    *irq = 0;
    *enc = frank_video_build_us() * board_cycles_per_us();
}

// Video > Output > Colour (Config::vga_colour, VGA_COLOUR_*) in MURR's terms: live.
void vga_set_colour(int mode) {
    static const int to_frank[] = {FRANK_VGA_DITHER, FRANK_VGA_CHECKER, FRANK_VGA_SOLID, FRANK_VGA_DITHER4};
    if (mode >= 0 && mode < 4) frank_video_set_vga_colour(to_frank[mode]);
}
