// The menu and the settings, as the C side of the firmware (main.c) sees them.
#pragma once
#include <stdint.h>
#include "amiga.h"

#ifdef __cplusplus
extern "C" {
#endif

// Read the settings (Config::load) from the mounted card; without a card the
// compiled-in defaults stay.
void ui_load_settings(void);
// Give the menu the framebuffer it draws into.
void ui_init(amiga_row_t *framebuffer);

// The settings main.c applies while booting (Config, from C).
int  settings_cpu_mhz(void);
bool settings_frame_skip(void);  // Video > Picture > Skip frames when late
bool settings_warp(void);        // warp now: Options > Warp (Win+F2), or Warp while loading and a drive busy
void settings_toggle_warp(void); // Win+F2
void settings_apply_chip_bus(void); // Machine > A1200 > Chip bus -> amiga_set_chip_bus(_params)
int  settings_vreg_mv(void);            // core voltage, mV
int  settings_flash_mhz(void);          // flash / PSRAM SCK limits (Options)
int  settings_psram_mhz(void);
int  settings_audio_out(void);
bool settings_dbg_uart(void);          // 0 auto, 1 PWM, 2 I2S
bool settings_hdmi_capture(void);      // Video > Output > Capture card mode (PIO HDMI)
int  settings_video_mode(void);        // Video > Output > Mode of the display in use (video_modes.h)
// After a reboot into a new video mode: ask whether to keep it (15 s, then the old
// one comes back with another reboot).  Call with the scanout running.
void ui_video_mode_confirm(void);
// Push the live sound settings (volume, HDMI audio) to the outputs.
void settings_apply_sound(void);
void settings_apply_video(void);
// Options > Overclock > SD card high speed to the mounted card (sdcard_set_high_speed).
void settings_apply_sd(void);     // picture position, centring (Video), render core (Debug)

// The performance band (UiStats.cpp, Win+F8): toggle it; after every emulated
// frame, the time amiga_run_frame() took (draws the band when it is on).
// The band's pixels (ui_stats_buffer_size() bytes, PSRAM); without one Win+F8 does nothing.
size_t ui_stats_buffer_size(void);
void ui_stats_buffer(void *p);
// UI_PSRAM_SCRATCH bytes of PSRAM for the menu's buffers that only the CPU
// touches (UiGfx's line, UiTree's disk set labels); without it they come from
// the heap when first needed.
#define UI_PSRAM_SCRATCH 4096
void ui_psram_scratch(void *p);
void ui_stats_toggle(void);
bool ui_stats_active(void);    // the band is shown (it reads the core's profile)
void ui_stats_frame(uint32_t emu_us, bool skipped);   // skipped: the frame was not drawn
void ui_stats_row(void *ctx, int row, amiga_row_t *r);   // amiga_config_t.row_done

#ifdef __cplusplus
}
#endif
