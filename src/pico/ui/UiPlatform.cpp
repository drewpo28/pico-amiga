// pico-amiga — the menu's hooks into the firmware (UiPlatform.h).
#include "UiPlatform.h"
#include "pico/stdlib.h"
#include "frank/platform.h"     // frank_reboot_clean
#include <stdio.h>
#include "input.h"
#include "machine.h"
#include "audio_out.h"
extern "C" {
#include "video.h"
}
#include "ui.h"
#include "UiGfx.h"
#include "UiDialog.h"
#include "OSDNewMenu.h"
#include "app/Config.h"

char shiftSymUS(char c) {
    switch (c) {
        case '-': return '_'; case '=': return '+';
        case '[': return '{'; case ']': return '}'; case '\\': return '|';
        case ';': return ':'; case '\'': return '"'; case '`': return '~';
        case ',': return '<'; case '.': return '>'; case '/': return '?';
        case '1': return '!'; case '2': return '@'; case '3': return '#';
        case '4': return '$'; case '5': return '%'; case '6': return '^';
        case '7': return '&'; case '8': return '*'; case '9': return '('; case '0': return ')';
        default:  return c;   // already shifted, or a non-shiftable char
    }
}

namespace nm {

void uiSleepMs(int ms) { sleep_ms((uint32_t)ms); }

const char* uiMachineName() {
    static char buf[48];
    snprintf(buf, sizeof buf, "%s, %s", machine_name(), machine_rom_name());
    return buf;
}

void uiAmigaReset() { input_request_reset(); }

}  // namespace nm

extern "C" void ui_load_settings(void) { Config::load(); }

extern "C" void ui_init(amiga_row_t *framebuffer) { nm::gfxSetFramebuffer(framebuffer); }

// Safe boot (main.c, after a boot that failed): the clocks below instead of the
// card's for this boot only.  Config keeps the card's values, so the menu shows
// and edits them and nothing safe is ever saved.
static bool s_safe_boot;
extern "C" void settings_safe_boot(bool on) { s_safe_boot = on; }
extern "C" bool settings_is_safe_boot(void) { return s_safe_boot; }
extern "C" bool settings_clocks_trial_begin(void) { return Config::clocksTrialBegin(); }
extern "C" void settings_clocks_trial_end(void) { Config::clocksTrialEnd(); }
extern "C" void ui_safe_boot_notice(void) {
    if (!s_safe_boot) return;
    sleep_ms(500);                       // let the display lock on
    nm::uiOsdMsg("The last boot failed.\n"
                 "Running without the overclock:\n"
                 "252 MHz, flash and PSRAM 63 MHz.\n"
                 "Lower Options > Overclock (F12);\n"
                 "a reboot applies the settings.", 2, 15000);
}

extern "C" int settings_cpu_mhz(void)   { return s_safe_boot ? 252 : Config::cpu_mhz; }
extern "C" bool settings_frame_skip(void) { return Config::frame_skip; }
extern "C" int settings_vreg_mv(void)   { return s_safe_boot ? 1600 : Config::vreg_mv; }
// Audio > Output: 3 (HDMI only) means nothing on a VGA display - the DAC then.
extern "C" int settings_audio_out(void) {
    return Config::audio_out == 3 && video_is_vga() ? 0 : Config::audio_out;
}
extern "C" bool settings_dbg_uart(void) { return Config::dbg_uart; }
extern "C" int settings_flash_mhz(void) { return s_safe_boot ? 66 : Config::max_flash_freq; }
extern "C" int settings_psram_mhz(void) { return s_safe_boot ? 66 : Config::max_psram_freq; }
extern "C" bool settings_hdmi_capture(void) { return Config::hdmi_capture; }

extern "C" int settings_video_mode(void) { return video_is_vga() ? Config::vga_vmode : Config::hdmi_vmode; }

// Booted into a video mode the user has not kept yet (Config::savePendingVideoMode):
// keep it, or go back to the old one and reboot - also when nobody answers, the
// picture may not be there at all.
extern "C" void ui_video_mode_confirm(void) {
    uint8_t h = Config::hdmi_vmode, v = Config::vga_vmode;
    if (!Config::loadPendingVideoMode(h, v)) return;
    sleep_ms(500);                       // let the display lock on
    const bool keep = nm::uiConfirmTimeout("Keep this video mode?", "Video mode", 15);
    Config::clearPendingVideoMode();
    if (keep) return;
    Config::hdmi_vmode = h;
    Config::vga_vmode = v;
    Config::save();
    OSD::esp_hard_reset();
}

extern "C" void settings_apply_video(void) {
    video_set_hpos(Config::hpos);
    if (video_is_vga()) vga_set_colour(Config::vga_colour);
    video_scanlines = Config::scanlines;
    video_set_crt(Config::crt_filter);
    amiga_set_fb_x0(Config::hpos ? AMIGA_FB_X0_WIDE : AMIGA_FB_X0_CENTRE);
    amiga_set_vcentre(Config::vcentre);
    amiga_render_async(true);            // Denise's rendering shared with core 1, always
    settings_apply_chip_bus();
}

// Machine > A1200 > Chip bus (a 68EC020 machine): off, a stock A1200's, or with
// its instruction cache counted (amiga_set_chip_bus_params).
extern "C" void settings_apply_chip_bus(void) {
    amiga_set_chip_bus(Config::chip_bus != 0);
    amiga_set_chip_bus_params(Config::chip_bus == 2 ? 2 : 6, 16);
    amiga_set_chip_bus_auto(Config::chip_bus == 3);   // Stock, the cache's speed while the music lags
}

// Options > Overclock > SD card high speed: live both ways on the mounted card
// (MURR's drivers/storage/sd_spi; the PC build's is a stub).
extern "C" void sdcard_set_high_speed(int enable);
extern "C" void settings_apply_sd(void) { sdcard_set_high_speed(Config::sd_high_speed); }

extern "C" void settings_apply_sound(void) {
    audio_set_volume(Config::volume * 16);
    // Audio > Filter / Stereo separation / Drive sound, and the floppy's speed
    // (Devices > Floppy drives): the core's, kept across its resets.
    amiga_set_audio_filter(Config::audio_filter);
    amiga_set_stereo_sep(Config::stereo_sep);
    amiga_set_drive_sound(Config::drive_sound);
    amiga_set_floppy_speed(Config::floppy_speed);
}

// Warp (main.c, every frame): Options > Warp / Win+F2, or Devices > Floppy drives >
// Warp while loading with a disk transfer in the last half second of Amiga time.
// Not the motor alone: games leave it on after loading (IK+ played its demo in
// warp).
extern "C" bool settings_warp(void) {
    if (Config::warp) return true;
    if (!Config::warp_load) return false;
    amiga_floppy_t st;
    amiga_floppy_status(&st);
    return st.drive >= 0 && st.motor && (st.dma || st.idle < 25);
}
extern "C" void settings_toggle_warp(void) { Config::warp = !Config::warp; }

namespace OSD {

void clickNoPause() {}

// MURR's reboot: core 1 off, the PSRAM back in SPI mode (in QPI it answers the
// boot ROM's flash probe on the shared bus), the boot clock and flash timing; asked
// for, so not a failed boot to the boot guard.
void esp_hard_reset() {
    frank_reboot_clean(false);
}

}  // namespace OSD
