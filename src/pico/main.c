// pico-amiga firmware: an Amiga 500 / 500+ on an RP2350 with QSPI PSRAM.
//
//   core 0: the platform (MURR: clocks, PSRAM, the heap, the boot guard;
//           external/murr, docs/murr/drivers.md), SD, input (USB host,
//           PS/2, NES pads), the emulator (src/amiga), audio (PWM, I2S or PCM5122)
//   core 1: HDMI scanout (MURR's HSTX driver through video_frank.c, or
//           video_pio.c on boards without HSTX pins), or VGA (video_vga.c) when a
//           VGA ladder is on the display pins
//
// The boot: MURR's constructor runs the boot guard (3 failed boots in a row
// enter BOOTSEL; a 16 s watchdog until frank_boot_ok()) and the SRAM heap, nothing
// board-specific (FRANK_RUNTIME_BOARD: the clock, the flash and PSRAM speeds and
// the core voltage are the card's settings, applied here), then main() below.
//
// PSRAM layout (2 MB minimum):
//   +0.0 MB  chip RAM 512 KB      +0.5 MB  slow RAM 512 KB ($C00000)
//            (A500+ / A600: 1 MB of chip RAM over both, no slow RAM)
//   +1.0 MB  Kickstart ROM        +1.5 MB  extended ROM (AROS) if present
//   +2.0 MB  16 KB: the Win+F8 band's pixels (UiStats.cpp), the floppy's MFM track,
//            at +32 KB the audio ring (16 KB: Paula writes it, the audio tick reads
//            it - no DMA; 16 KB of SRAM given back, 2026-11-09)
//            at +48 KB the PC profiler's tables (4 KB: the heap had no 4 KB left
//            with the menu open, and the SDK's calloc panics), at +52 KB the
//            UART log's ring (4 KB, the same reason: Snapshots ran out with it)
//   +2.0 MB + 56 KB  DMS images: the decoder's work area, then 880 KB per drive
//            (machine.cpp; DF0..DF3 fit in 8 MB, a 2 MB PSRAM takes no DMS
//            and has no Win+F8 band)
// With 8 MB or more the chip RAM area is 2 MB (the A600 with an A601: Machine >
// A600 chip RAM) and everything from the Kickstart ROM on sits 1 MB higher.
//
// ROMs: the built-in ones (roms.h, picked in the Machine menu), or from the card:
//   Machine > Custom ROM picks a 256 or 512 KB Kickstart image on the card
//   (default /pico-amiga/kick.rom; AROS works); an ext.rom in its folder is the 512 KB
//   extended ROM at $E00000 (optional, AROS needs it)
// Disks: Devices > Floppy drives > DF0 picks an ADF on the card (streamed from it) or a DMS (unpacked
//   into PSRAM, write-protected); without a pick,
//   /pico-amiga/df0.adf goes into DF0 by itself.
// Settings: /.config/pico-amiga/<board>/storage.nvs (app/Config.h).
//
// Boot failures paint the screen one colour and blink the LED:
//   red = no PSRAM answered on any chip select, yellow = a PSRAM answered its
//   ID but failed the read-back (wiring: a resoldered chip fixed one on M1),
//   magenta = no ROM and no card, blue = no ROM.
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/vreg.h"
#include "frank/platform.h"
#ifndef FRANK_HOST                  // the PC build has no MURR video (host/sdl stands in)
#include "frank/video.h"
#endif
#include "ff.h"
#include "amiga.h"
#include "audio_out.h"
#include "input.h"
#include "video.h"
#include "ui/ui.h"
#include "machine.h"
#include "board.h"
#include "dbg_uart.h"

#ifndef CPU_MHZ
#define CPU_MHZ 378
#endif
#ifndef PWM_PIN0
#define PWM_PIN0 -1
#endif
#ifndef PWM_PIN1
#define PWM_PIN1 -1
#endif

#define KB (1024u)
#define MB (1024u * 1024u)

static amiga_row_t fb[AMIGA_FB_H];
#define AUDIO_FRAMES 4096                // the ring: 16 KB in PSRAM (the layout below)

static FATFS fs;

// ---- the platform's numbers, from the settings (MURR applies them) -------------
// mV -> the SDK's step (the menu's list; anything else: 1.60 V, the tested one), as
// the number frank_clocks_apply takes (the PC build's vreg enum is anonymous).
static unsigned vreg_for(int mv) {
    static const struct { uint16_t mv; uint8_t v; } k[] = {
        { 1150, VREG_VOLTAGE_1_15 }, { 1200, VREG_VOLTAGE_1_20 }, { 1250, VREG_VOLTAGE_1_25 },
        { 1300, VREG_VOLTAGE_1_30 }, { 1350, VREG_VOLTAGE_1_35 }, { 1400, VREG_VOLTAGE_1_40 },
        { 1500, VREG_VOLTAGE_1_50 }, { 1600, VREG_VOLTAGE_1_60 }, { 1650, VREG_VOLTAGE_1_65 },
        { 1700, VREG_VOLTAGE_1_70 }, { 1800, VREG_VOLTAGE_1_80 },
    };
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) if (k[i].mv == mv) return k[i].v;
    return VREG_VOLTAGE_1_60;
}

// The core voltage, clk_sys = `mhz` (252/378/504/540 are the menu's values; 252 if
// it cannot be reached) and the flash at the fastest SCK = clk_sys / n under
// `flash_mhz`, with the transition timing MURR knows (platform/clocks.c).
// Returns the clock applied.
static int clock_overclock(int mhz, int flash_mhz, int vreg_mv) {
    if (flash_mhz < 33 || flash_mhz > 133) flash_mhz = 66;
    const bool ok = frank_clocks_apply((unsigned)mhz, vreg_for(vreg_mv), (unsigned)flash_mhz, -1);
    const uint32_t sys = clock_get_hz(clk_sys);
    // clk_peri (the UART, I2C and the SD card's SPI): the SDK leaves it at 150 MHz
    // at most (126 from 252 / 378 / 504); ours goes to 300 (252 at 504 and 252, 189
    // at 378), where the SPI's even dividers reach 42 / 47.25 MHz for a card in high
    // speed (docs/murr/drivers.md: the SD item).  dbg_uart_reclock() and the SD
    // driver re-derive their rates from it.
    const uint32_t div = (sys + 300000000u - 1u) / 300000000u;
    clock_configure_int_divider(clk_peri, 0, CLOCKS_CLK_PERI_CTRL_AUXSRC_VALUE_CLK_SYS, sys, div);
    return ok ? mhz : 252;
}

// Hard ceiling on the PSRAM SCK, whatever the menu says: 135 MHz is the highest
// hw-proven clock (540 / 4); 168 MHz (504 / 3) failed on pico-speccy, and the SDK's
// read delay for it (its boards' tuned rxdelay) is not applied to a run-time board.
#define PSRAM_QMI_SCK_HW_MAX_MHZ PSRAM_SCK_HW_MAX_MHZ   // ui/ui.h, with the rule

// Core 1: the scanout, and Denise's rendering (amiga_render_async).  MURR's
// LUT HDMI (the PIO boards) builds its lines here, between the renderer's steps
// (frank_video_pump: a line when the DMA is within three of the last built, else
// nothing; a no-op on HSTX, whose line IRQ builds).  The old video_pio.c never
// returns from video_start(): its encode loop pumps the renderer itself.
static void core1_main(void) {
    video_start(fb);
    frank_prof_core1_init();         // Debug > PC profiler: this core's sampler (MURR's, idle until asked)
    for (;;) {
#ifndef FRANK_HOST
        if (frank_video_pump()) continue;   // the LUT's lines (PIO HDMI), ahead of the beam
#endif
        amiga_render_pump();
    }
}

// PICO_DEFAULT_LED_PIN 255 = no LED (ZERO2, the stock W module's is on the radio).
#if defined(PICO_DEFAULT_LED_PIN) && PICO_DEFAULT_LED_PIN < NUM_BANK0_GPIOS
#define HAVE_LED 1
#endif

static void led_init(void) {
#ifdef HAVE_LED
    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
#endif
}
static void led(bool on) {
#ifdef HAVE_LED
    gpio_put(PICO_DEFAULT_LED_PIN, on);
#else
    (void)on;
#endif
}

static void __attribute__((noreturn)) fail(uint16_t colour) {
    // The board booted; it is the setup that is wrong: not a failed boot to the
    // boot guard (three would hide this screen behind BOOTSEL), and no watchdog.
    frank_boot_ok();
    frank_watchdog_stop();
    amiga_fb_fill(fb, colour);
    for (;;) {
        led(true);  sleep_ms(150);
        led(false); sleep_ms(850);
        input_poll();
    }
}

// MURR's SD driver (drivers/storage/sd_spi): the SPI divider follows clk_sys, re-derived after a clock change.
void sdcard_reclock(void);
extern volatile uint8_t  g_sd_hs_mode;   // 0 default, 0x80 the card has no high speed, 0x81 none passed, else on
extern volatile uint32_t g_sd_sck_hz;    // the card's SCK now

// A DBG_UART_DEFAULT_ON build logs from the first line, whatever the card says,
// each boot step flushed before the next: where a board stops is the last line.
#ifdef DBG_UART_DEFAULT
#define BOOT_STEP(...) do { printf("boot: " __VA_ARGS__); printf("\n"); dbg_uart_flush(); } while (0)
#else
#define BOOT_STEP(...) do {} while (0)
#endif

int main(void) {
#ifdef DBG_UART_DEFAULT
    dbg_uart_start(true);
    BOOT_STEP("pico-amiga " PORT_VERSION " (" CONFIG_BOARD_TAG "), clk_sys %u MHz", (unsigned)(clock_get_hz(clk_sys) / 1000000));
#endif
    board_flash_probe();             // first: it leaves XIP and boot2 resets the flash timing
    BOOT_STEP("flash JEDEC %02X-%02X-%02X, QE %u", board_flash_jedec()[0], board_flash_jedec()[1],
              board_flash_jedec()[2], board_flash_qe());
    led_init();
    // The card first, at the boot clock: storage.nvs says which clock to run at.
    const bool card = f_mount(&fs, "", 1) == FR_OK;
    if (card) ui_load_settings();
    // The mount above already switched the card to high speed (the driver's
    // default); an Off in the settings takes it back to 25 MHz here, and an On
    // is re-tested at the new clock by sdcard_reclock below.
    if (card) settings_apply_sd();
    // An overclock the board does not hold hangs or crashes it before the menu
    // can lower it (the flash has no fall-back: the code itself reads wrong), and
    // the card would set it again on every boot.  So the boot after a failed one
    // runs at safe clocks; the one after that tries the card's again.  Two signs
    // of a failed boot: the card's note of clocks on trial (it survives any reset;
    // seen on the board, flash at 168 MHz: a lockup in the first flash fetch, and
    // the reset that followed had cleared the watchdog's scratch), and MURR's boot
    // guard for clocks that had been good (a watchdog reboot keeps its count).
    const bool trial_failed = card && settings_clocks_trial_begin();
    if (trial_failed || board_last_boot_failed()) settings_safe_boot(true);
    BOOT_STEP("card %s; overclock to %d MHz, flash <= %d MHz, %d mV", card ? "ok" : "none",
              settings_cpu_mhz(), settings_flash_mhz(), settings_vreg_mv());
    const int mhz = clock_overclock(settings_cpu_mhz(), settings_flash_mhz(), settings_vreg_mv());
    dbg_uart_reclock();
    BOOT_STEP("clk_sys %d MHz", mhz);
    if (dbg_uart_start(settings_dbg_uart()))
        printf("\npico-amiga " PORT_VERSION ": %d MHz, flash <= %d MHz, card %s, flash QE %u\n",
               mhz, settings_flash_mhz(), card ? "ok" : "none", board_flash_qe());
    if (settings_is_safe_boot()) printf("SAFE BOOT: the last boot failed, the card's overclock is not applied\n");
    // After the log is up: the high speed self-test at the new clock logs its
    // "[SD] high speed" lines (the mount's, at the boot clock, went nowhere).
    if (card) {
        sdcard_reclock();
        printf("sd: %s, %u kHz\n", g_sd_hs_mode == 0 ? "default speed" : g_sd_hs_mode == 0x80 ? "no high speed (card)"
               : g_sd_hs_mode == 0x81 ? "high speed failed its self-test" : "high speed", (unsigned)(g_sd_sck_hz / 1000));
    }
    // PSRAM first: its bring-up runs QMI direct mode, during which nothing on
    // either core may fetch from flash (core 1 is not started yet, USB is off).
    // The SDK probes the board file's chip selects in its order, skipping the
    // pins this chip package lacks (the module's pin first, then the carrier's
    // PSRAM pads). A chip on GPIO 0 takes the UART log's pin on MURM2 / PICO_PC (the
    // log goes dark from there) and PICO_PC's PS/2 clock (that keyboard is USB then).
    const int psram_mhz = settings_psram_mhz() < PSRAM_QMI_SCK_HW_MAX_MHZ ? settings_psram_mhz()
                                                                          : PSRAM_QMI_SCK_HW_MAX_MHZ;
    BOOT_STEP("psram: CS1 GPIO %u first (chip %c)", frank_psram_cs(), board_chip_package());
#ifdef DBG_UART_TX_PIN
    dbg_uart_flush();   // a candidate may be the log's own pin: its bytes out first
#endif
    const uint32_t psram = frank_psram_probe((unsigned)psram_mhz);
    const unsigned psram_cs = frank_psram_cs();
#ifdef DBG_UART_TX_PIN
    // a failed probe of the log's pin released it: the log back, unless a chip sits there
    if (dbg_uart_active() && !(psram && psram_cs == DBG_UART_TX_PIN))
        dbg_uart_pins();
#endif
    BOOT_STEP("psram %u KB on CS1 GPIO %u", (unsigned)(psram / KB), psram_cs);
    // The platform is up: the SDK's boot log (the reset's cause, the clocks, the
    // PSRAM, the heap) into ours, its stall watcher on.  The PSRAM stays the
    // machine's (the layout above), not malloc's: no frank_heap_add_psram().
    frank_init("pico-amiga", PORT_VERSION);
    video_select();                  // VGA or HDMI on the display pins
    video_set_mode(settings_video_mode(), mhz);
    BOOT_STEP("video %s, mode %d", video_is_vga() ? "VGA" : "HDMI", video_mode());
    // Core 1 on the SDK's stack in main RAM (FRANK_CORE1_STACK, 4 KB here): the
    // pico-sdk's default put it in SCRATCH_X, right under core 0's 4 KB stack
    // (SCRATCH_Y), where a deep menu call on core 0 overwrote it (an .m3u pick
    // crashed core 1).  Core 0's is the SDK's 8 KB region at the top of RAM.
    frank_launch_core1(core1_main);
    BOOT_STEP("core 1 started");
    audio_out_pcm5122_present();     // probe before the PS/2 keyboard takes GP2/3 (ZERO2)
    BOOT_STEP("pcm5122 probed");
    input_init();
    BOOT_STEP("input up");
    // This boot counts as good from here (before the ROM and the disks: a bad one
    // of those is the card's fault, not a reason for BOOTSEL), and no watchdog
    // from here on: the menu, a DMS unpacked, an LhA extracted run longer than
    // one allows and have nowhere to feed it.
    frank_boot_ok();
    frank_watchdog_stop();
    if (card) settings_clocks_trial_end();   // these clocks boot: no note for them next time
    printf("psram %u KB (SCK <= %d MHz), video %s\n", (unsigned)(psram / KB), psram_mhz,
           video_is_vga() ? "VGA" : "HDMI");
    if (psram < 2 * MB) {
        // red: nothing answered; yellow: a part answered its ID and failed the read-back
        uint8_t mf, kgd;
        const int answered = frank_psram_answered_cs(&mf, &kgd);
        if (answered >= 0)
            printf("psram: a part on CS1 GPIO %d answered ID %02X %02X and failed its read-back\n", answered, mf, kgd);
        fail(answered >= 0 ? 0xFF0 : 0xF00);
    }
    uint8_t *ps = (uint8_t *)FRANK_PSRAM_BASE;

    amiga_config_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.chip_ram = ps;              // sizes and chipset: machine_select_rom (Config::machine)
    cfg.slow_ram = ps + 512 * KB;
    // The chip RAM area (2 MB from 8 MB of PSRAM on), the ROMs after it, then the
    // Win+F8 band's pixels (16 KB), the floppy's MFM track and the DMS area.  A
    // 2 MB PSRAM has no band, and its track comes from the heap.
    const uint32_t chip_area = psram >= 8 * MB ? 2 * MB : 1 * MB;
    uint8_t *const hi = ps + chip_area + 1 * MB;
    const uint32_t misc = 80 * KB;
    _Static_assert(FRANK_PROF_BUFFER_BYTES <= 16 * 1024, "the profiler's 16 KB at hi + 64 KB");
    if (ui_stats_buffer_size() > 16 * KB || AMIGA_TRACK_WORDS * 2 > 16 * KB)
        fail(0xF00);                 // a build error in all but name
    const bool more = psram > chip_area + 1 * MB + misc;
    if (more) ui_stats_buffer(hi);
    cfg.track = more ? (uint16_t *)(hi + 16 * KB) : malloc(AMIGA_TRACK_WORDS * 2);
    if (!cfg.track) fail(0xF00);
    int16_t *audio_ring = more ? (int16_t *)(hi + 32 * KB) : malloc(AUDIO_FRAMES * 4);
    if (!audio_ring) fail(0xF00);
    if (more) dbg_uart_move_ring(hi + 48 * KB, 8 * KB);   // Debug > UART log's ring (8 KB), out of the heap
    if (more) ui_psram_scratch(hi + 56 * KB);   // the menu's line and labels (4 KB), out of the heap
    if (more) machine_cd_mem(hi + 60 * KB);     // the CD32's TOC and NVRAM (4 KB), out of the heap
    if (more) frank_prof_buffer(hi + 64 * KB);  // Debug > PC profiler's samples (16 KB, MURR's)
    machine_init(ps + chip_area, ps + chip_area + 512 * KB, more ? hi + misc : NULL,
                 more ? psram - (chip_area + 1 * MB) - misc : 0, chip_area);

    // The card holds the settings, the disks and an optional Custom ROM; with a
    // built-in ROM the machine also boots without one.
    ui_init(fb);                     // the menu draws into fb
    BOOT_STEP("menu up, picking the ROM");
    if (card) machine_home_migrate();
    if (!machine_select_rom(&cfg)) fail(card ? 0x00F : 0xF0F);

    cfg.framebuffer = fb;
    cfg.audio_ring = audio_ring;
    cfg.audio_frames = AUDIO_FRAMES;
    cfg.row_done = ui_stats_row;     // the Win+F8 band and the drive icon, drawn on their rows before they are shown
    cfg.prof_clock = board_cycles;   // where the frame time goes (Win+F8, second page)
    amiga_init(&cfg);
    BOOT_STEP("amiga up: %s, %s", machine_name(), machine_rom_name());
    if (card) machine_restore_disks();

    if (dbg_uart_active() && psram >= 8 * MB) board_psram_bench(ps + 1 * MB);   // chip RAM's upper half, before anything runs in it
    BOOT_STEP("disks restored, audio next");
    audio_out_start(audio_ring, AUDIO_FRAMES, settings_audio_out());
    settings_apply_sound();
    settings_apply_video();
    printf("%s (%u KB chip, %u KB fast), kickstart %s, audio %s\n", machine_name(), (unsigned)(machine_chip_size() / KB),
           (unsigned)(machine_fast_size() / KB), machine_rom_name(), audio_out_name());
    if (card) ui_video_mode_confirm();
    ui_safe_boot_notice();

    // A frame starts when the scanout is 70% into its picture.  There is one
    // framebuffer: Denise (core 1) paints row r while the scanout reads it, and
    // starting at the frame's top, a frame that takes about as long as the
    // scanout (copper-heavy demos: 18-20 ms) crossed the beam halfway down - two
    // frames in one picture, the cut moving.  From 70% on, each row is painted
    // after the scanout has shown it and before it shows it again, for frames
    // of ~5 to 20 ms with the render up to ~4 ms behind the emulation: one frame
    // of latency, never a cut.
    const uint32_t total = video_frame_lines();
    uint32_t next = video_lines();
    next += total * 7 / 10 + total - next % total;
    for (uint32_t frame = 0;; frame++) {
        // Warp (Options > Warp, Win+F2, or Warp while loading with a drive busy):
        // no wait for the grid, the sound silent (the ring fills faster than it
        // plays), a picture drawn only when the scanout has begun a new one.
        // Back from it, the grid starts over where a frame would.
        static bool warping;
        static uint32_t warp_vf;
        const bool warp = settings_warp();
        if (warp != warping) {
            warping = warp;
            amiga_set_audio_mute(warp);
            if (!warp) {
                next = video_lines();
                next += total * 7 / 10 + total - next % total;
            }
        }
        if (!warp)
            while ((int32_t)(video_lines() - next) < 0) input_poll();
        dbg_uart_poll();
        // A slow frame simply runs late (the next starts at once, back on the
        // grid); more than a frame late, the grid moves on.
        const uint32_t late = warp ? 0 : video_lines() - next;
        if (!warp) next += total + late / total * total;
        input_poll();
        input_frame();
        const int reset = input_reset_requested();
        if (reset) amiga_reset(reset == 2);
        amiga_set_profiling(dbg_uart_active() || ui_stats_active());   // the PERF line or Win+F8 reads it
        // Video > Picture > Skip frames when late: a frame that starts over a
        // millisecond behind its grid is emulated but not drawn (no bitplane reads,
        // nothing for core 1), until the emulation is back on the grid - it keeps
        // its 50 frames a second and the picture gives way, as little as it takes:
        // drawn frames of 21 ms skip one in three or four, of 26 ms with skipped
        // ones of 16.5 two in three (Roots' 8-plane hires title; skipping every
        // other frame and never two in a row left it at 45 fps, its music
        // dragging).  A drawn frame so starts on the grid, where the scanout does
        // not cross it.  After SKIP_MAX in a row one is drawn whatever the delay:
        // when the CPU alone takes over 20 ms the picture still moves.
        enum { SKIP_MAX = 4 };
        static uint8_t skipped;
        bool skip = settings_frame_skip() && late > total / 20 && skipped < SKIP_MAX;
        // Interlace that does not fit (the CD32's boot screen: 8 planes of hires,
        // 23 ms a drawn frame, 12 of them PSRAM reads): one field is drawn, on
        // both fields' lines (denise.c), and the other field's frames are not -
        // 25 pictures a second at an even pace, half the lines.  Skipped by
        // lateness the same field came up again and again while the other's
        // lines stayed frames old (stripes that jumped), and in pairs the
        // picture moved two frames in four.  Back to both fields once 50 drawn
        // frames in a row took under 18 ms.
        static bool one_field;
        static uint8_t fits;
        const int lace = amiga_lace_field();
        if (lace < 0) one_field = false;
        else {
            if (skip && !one_field) { one_field = true; fits = 0; }
            if (one_field && lace == 1) skip = true;
        }
        if (warp) {
            skip = video_frames() == warp_vf;
            if (!skip) warp_vf = video_frames();
        }
        amiga_set_render_skip(skip);
        skipped = skip ? skipped + 1 : 0;
        // Code in fast RAM slows down when late (always, with a fast RAM board):
        // there a 68EC020 runs twice the instructions it does from chip RAM, and
        // the demo fills
        // them (Roots' particle part: 42k a frame, ~14 ms of core 0, mostly
        // PSRAM misses of its own data - a faster core cannot make up for them).
        // Only when the emulation itself is what runs late: a frame that was not
        // drawn (or any over 19 ms, with skipping off) and still took over 15 ms
        // charges each instruction from fast RAM an eighth of a colour clock
        // more (two such a frame); frames emulated in under 13 ms give one back
        // every 4.  (19 ms for skipped frames, log 11:30, never fired in Roots'
        // particle part: its skipped frames take 17-19.5 ms, and with the drawn
        // ones it still fell behind - 20-28 skips a second.)  A late
        // frame alone is no reason: Roots' AGA title stills are late from their
        // drawing (rd + ren 10-15 ms, cpu 2-5) - throttled to 48 there (log
        // 11:25) its fades crawled and it took 15 s to come back.  The CPU so
        // settles where the board keeps up, at full speed wherever it does.
        // Bench: 8 -> ~27k instructions a frame there, 16 -> ~20k (chip RAM: 16k).
        enum { THR_MAX = 48 };
        static uint8_t thr, thr_calm;
        static uint32_t emu_last;
        static bool skip_last;
        if (machine_fast_size()) {
            const bool over = settings_frame_skip() ? skip_last && emu_last > 15000 : emu_last > 19000;
            if (over) { thr = thr + 2 > THR_MAX ? THR_MAX : thr + 2; thr_calm = 0; }
            else if (thr && emu_last < 13000 && ++thr_calm >= 4) { thr--; thr_calm = 0; }
        } else thr = 0;
        amiga_set_fast_throttle(thr);
        perf_log_throttle(thr);
        const uint32_t t_emu = time_us_32();
        amiga_run_frame();
        const uint32_t emu_us = time_us_32() - t_emu;
        emu_last = emu_us;
        skip_last = skip;
        if (one_field && !skip) {
            if (emu_us >= 18000) fits = 0;
            else if (++fits >= 50) one_field = false;
        }
        ui_stats_frame(emu_us, skip);
        machine_frame();
        perf_log_frame(emu_us, skip);
        // LED: blinks only for the first 3 s after power-on (a board reboot
        // included) and after a hard reset of the Amiga (a machine or Kickstart
        // change) - slow = no keyboard, fast = keyboard mounted - then off.
        enum { BLINK_FRAMES = 150 };
        static uint32_t blink_from, resets_seen;
        if (machine_hard_resets() != resets_seen) { resets_seen = machine_hard_resets(); blink_from = frame; }
        led(frame - blink_from < BLINK_FRAMES && (frame & (input_keyboard_mounted() ? 8 : 32)) != 0);
    }
}
