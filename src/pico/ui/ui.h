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
// Safe boot: the four clock settings below read as 252 MHz, 1.60 V (a card-less boot's), flash and
// PSRAM <= 66 MHz until the next boot, whatever the card says (main.c, after a
// boot that never came up); the notice says so on the screen.
void settings_safe_boot(bool on);
bool settings_is_safe_boot(void);
void ui_safe_boot_notice(void);
// The card's note of clocks not booted with yet (Config::clocksTrialBegin / End):
// begin before they are applied (true: they broke the last boot), end once up.
bool settings_clocks_trial_begin(void);
void settings_clocks_trial_end(void);
bool settings_frame_skip(void);  // Video > Picture > Skip frames when late
bool settings_warp(void);        // warp now: Options > Warp (Win+F2), or Warp while loading and a drive busy
void settings_toggle_warp(void); // Win+F2
void settings_apply_chip_bus(void); // Machine > A1200 > Chip bus -> amiga_set_chip_bus(_params)
int  settings_vreg_mv(void);            // core voltage, mV
int  settings_flash_mhz(void);          // flash / PSRAM SCK limits (Options)
int  settings_psram_mhz(void);
// The QMI SCK (kHz) a limit gives at clk_sys `cpu_mhz`: MURR's rules, the whole
// divider of platform/clocks.c (flash: up to 1/16 over the limit is let through)
// and platform/psram.c (never past PSRAM_SCK_HW_MAX_MHZ, main.c's ceiling).
#define PSRAM_SCK_HW_MAX_MHZ 135
static inline unsigned flash_sck_khz(unsigned cpu_mhz, unsigned limit_mhz) {
    unsigned d = (cpu_mhz * 16u + limit_mhz * 15u - 1u) / (limit_mhz * 16u);
    if (d < 1u) d = 1u;
    if (d == 1u && cpu_mhz >= 166u) d = 2u;
    return cpu_mhz * 1000u / d;
}
static inline unsigned psram_sck_khz(unsigned cpu_mhz, unsigned limit_mhz) {
    if (limit_mhz > PSRAM_SCK_HW_MAX_MHZ) limit_mhz = PSRAM_SCK_HW_MAX_MHZ;
    unsigned d = (cpu_mhz + limit_mhz - 1u) / limit_mhz;
    if (d == 1u && cpu_mhz > 100u) d = 2u;
    return cpu_mhz * 1000u / d;
}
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
// A line at the top centre of the running picture for 1.5 s ("Warp on"); nothing
// waits for it.  Up to 26 characters; needs the band's buffer.
void ui_osd_label(const char *msg);

#ifdef __cplusplus
}
#endif
