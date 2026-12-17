// pico-amiga — the performance band (Win+F8), after pico-speccy's F8 stats
// (OSD::drawStats): a few short lines in the UI face over the bottom of the
// picture, refreshed every 25 frames (~0.5 s).  The Amiga repaints the whole
// framebuffer each frame, so the band is kept as pixels and put back into each
// of its rows by the core's row_done hook (ui_stats_row) before the row reaches
// the framebuffer (amiga_set_overlay_rows): drawn after the frame it flickered,
// and put back after Denise's repaint a line could still slip through.  Win+F8 steps
// off -> summary -> breakdown -> off.
//
// Summary:
//   EMU 14.2ms  141%    time amiga_run_frame() took, and the speed that makes
//                       (100% = exactly the 20 ms of a PAL frame)
//   FPS 46.2/50 378MHz  frames drawn / frames emulated per wall-clock second
//                       (the drawn ones orange while some are skipped: the
//                       frame skip), the CPU clock
//   DF0 TR40.1 SEC05 RD the drive (pico-speccy's TR/SEC line): cylinder.head, the
//                       sector the last disk DMA started at (-- for the gap),
//                       RD / WR = disk DMA,
//                       ON = motor, refreshed every 5 frames
//   HD 0012345 RD 640K  or the IDE hard disk's, in the same line, whichever of the
//                       two moved data last: the block the last transfer moved,
//                       RD / WR while one runs (and a moment after), the rate over
//                       the last refresh (K/s, M/s)
//
// The drive icon (pico-speccy's FDD lamp, Video > Picture > Drive icon): a floppy
// in the top right corner while the disk DMA runs and a moment after; blue =
// read, red = write; the hard disk's icon left of it, the same way. Their rows
// go through the same row_done hook as the band's (the core's second overlay
// range).
//
// The label (ui_osd_label: Win+F2, Win+J, Win+M, the quick slots): one line at the
// top centre for 1.5 s, over the running Amiga - nothing waits for it.  Kept as
// pixels after the band's and put back by the same hook; its rows share the
// icon's overlay range (both sit 4 rows under the top).
// Breakdown (amiga_get_profile, ms per Amiga frame):
//   CPU  9.1 REN 22.3   the 68000 (blits excluded), the Denise render (on core 1
//                       when it renders there)
//   COP  1.2 BLT  3.0   the copper (renders excluded), the blitter
//   OTH  4.5            Paula, floppy, CIAs, the scheduler
#include <stdio.h>
#include <string.h>
#include "ui.h"
#include "UiGfx.h"
#include "app/Config.h"
#include "pico/time.h"
extern "C" {
#include "amiga.h"
#include "board.h"
}

namespace nm {

static uint8_t  s_page;             // 0 off, 1 summary, 2 breakdown
static char     s_l[3][24];
static int      s_lines;
static uint32_t s_frames, s_emu_sum, s_t0;
static amiga_profile_t s_prof;       // the profile at the last refresh (perf_log.c keeps its own)
static bool     s_dirty;            // the text changed: draw the band again
static char     s_disk[24];         // the summary's disk line as last drawn (DF or HD)
static uint32_t s_hd_blocks;        // its blocks moved at the last refresh
static uint32_t s_hd_rate;          // bytes per second over the last refresh

// The band as drawn: framebuffer rectangle and its pixels.
enum { BAND_COLS = 19, BAND_W = (BAND_COLS + 2) * UI_FONT_W + 4, BAND_H = 3 * UI_FONT_H + 6 };
// In PSRAM (ui_stats_buffer): 9 KB of SRAM is most of the menu's heap. Read by
// ui_stats_row on the render core, a few KB a frame, only while the band is on.
static uint16_t (*s_px)[BAND_W];
// The label's pixels, after the band's in the same buffer.
enum { LBL_COLS = 26, LBL_W = (LBL_COLS + 2) * UI_FONT_W, LBL_H = UI_FONT_H + 2, LBL_US = 1500000 };
static uint16_t (*s_lpx)[LBL_W];
static char     s_ltxt[LBL_COLS + 1];
static bool     s_lnew;             // a text to draw (ui_osd_label)
static volatile bool s_lbl;         // shown (the overlay rows)
static int      s_lbx, s_lby, s_lbw;
static uint32_t s_lt0;              // when it appeared
static int      s_bx, s_by, s_bw, s_bh;

static uint8_t           s_skips;             // frames not drawn in this refresh period
static bool              s_skipping;          // ...there were some in the last one: the FPS is orange

static void drawBand() {
    gfxComputeSurface();
    gfxInstallPalette();
    const int g = glyphW();
    // As wide as the longest line plus one blank column each side.
    int cols = 0;
    for (int i = 0; i < s_lines; i++) {
        const int n = (int)strlen(s_l[i]);
        if (n > cols) cols = n;
    }
    if (cols > BAND_COLS) cols = BAND_COLS;
    const int w = (cols + 2) * g + 4, h = s_lines * UI_FONT_H + 6;
    const int x = Sf.w - w - 4, y = Sf.h - h - 4;
    fill(x, y, w, h, C_PANEL);
    frame(x, y, w, h, C_SEP);
    for (int i = 0; i < s_lines; i++)      // one blank column of padding on the left
        text(x + 2 + g, y + 3 + i * UI_FONT_H, s_l[i], i ? C_TEXT : C_WHITE);
    // "FPS nn.n" (the drawn frames) in orange while some are being skipped: the
    // emulation keeps its 50 a second, the picture does not.  The framebuffer
    // is 0x0RGB here, so the colour need not be one of the menu's.
    if (s_page == 1 && s_skipping) {
        const uint16_t* top = gfxRowDirect(Sf.oy + y + 1);
        const uint16_t panel = top ? top[Sf.fbx + x + 1] : 0;
        for (int r = 0; r < UI_FONT_H; r++) {
            uint16_t* row = gfxRowDirect(Sf.oy + y + 3 + UI_FONT_H + r);
            if (!row) break;
            for (int i = 0; i < 8 * g; i++) {
                uint16_t* px = &row[Sf.fbx + x + 2 + g + i];
                if (*px != panel) *px = 0xF80;
            }
        }
    }
    s_bx = Sf.fbx + x; s_by = Sf.oy + y;
    s_bw = w < BAND_W ? w : BAND_W;
    s_bh = h < BAND_H ? h : BAND_H;
    for (int r = 0; r < s_bh; r++) {
        const uint16_t* src = gfxRowDirect(s_by + r);
        if (!src) { s_bh = 0; break; }
        for (int i = 0; i < s_bw; i++) s_px[r][i] = src[s_bx + i];
    }
}

// The drive icon: 8 x 8 lowres pixels, B = body (the state's colour), L = label.
static const char* const kFloppy[8] = {
    "BBBBBBB.", "BB...BBB", "BB...BBB", "BBBBBBBB",
    "BLLLLLLB", "BLLLLLLB", "BLLLLLLB", "BBBBBBBB",
};
// The hard disk's: a drive with its activity light (A = the light).
static const char* const kHdd[8] = {
    "........", "BBBBBBBB", "BLLLLLLB", "BBBBBBBB",
    "BBBBBBBB", "BBBBBAAB", "BBBBBBBB", "........",
};
// The CD32's drive: a disc, its inner ring light, the hole showing the picture.
static const char* const kCd[8] = {
    "..BBBB..", ".BBBBBB.", "BBBLLBBB", "BBL..LBB",
    "BBL..LBB", "BBBLLBBB", ".BBBBBB.", "..BBBB..",
};
static volatile bool     s_lamp;              // either icon shown (the overlay rows)
static volatile bool     s_fd_on, s_hd_on;    // which
static volatile bool     s_is_cd;             // the second one is the CD32's drive (diskStatus)
static volatile uint16_t s_lamp_col, s_hd_col;// body colours
static int               s_lx, s_ly;          // framebuffer column / row of the corner icon's top left (the HDD's: 12 left of the floppy's)
static int               s_ov[2][2];          // the overlay ranges as last set

static void setOverlay(int which, int y0, int y1) {
    if (s_ov[which][0] == y0 && s_ov[which][1] == y1) return;
    s_ov[which][0] = y0; s_ov[which][1] = y1;
    amiga_set_overlay_rows(which, y0, y1);
}

// The rows row_done must see: the band's (range 0) and the icon's (range 1).
static void updateOverlay() {
    if (s_page && s_bh) setOverlay(0, s_by, s_by + s_bh); else setOverlay(0, 0, 0);
    // range 1: the icon's rows and the label's, both near the top
    int y0 = 0, y1 = 0;
    if (s_lamp) { y0 = s_ly; y1 = s_ly + 8; }
    if (s_lbl) {
        if (y1 <= y0) { y0 = s_lby; y1 = s_lby + LBL_H; }
        else {
            if (s_lby < y0) y0 = s_lby;
            if (s_lby + LBL_H > y1) y1 = s_lby + LBL_H;
        }
    }
    setOverlay(1, y0, y1);
}

// The label: drawn into the picture once, its pixels kept for ui_stats_row.
static void drawLabel() {
    gfxComputeSurface();
    gfxInstallPalette();
    const int g = glyphW();
    int w = ((int)strlen(s_ltxt) + 2) * g;
    if (w > LBL_W) w = LBL_W;
    if (w > Sf.w) w = Sf.w;
    const int x = (Sf.w - w) / 2, y = 4;
    s_lbl = false;                      // not the old pixels while these are copied
    fill(x, y, w, LBL_H, C_SEL_BG);
    text(x + g, y + 1, s_ltxt, C_WHITE);
    s_lbx = Sf.fbx + x; s_lby = Sf.oy + y; s_lbw = w;
    for (int r = 0; r < LBL_H; r++) {
        const uint16_t* src = gfxRowDirect(s_lby + r);
        if (!src) return;
        for (int i = 0; i < w; i++) s_lpx[r][i] = src[s_lbx + i];
    }
    s_lt0 = time_us_32();
    s_lbl = true;
}

// Where the icon goes: the top right corner.
static void placeLamp() {
    gfxComputeSurface();
    s_lx = Sf.fbx + Sf.w - 8 - 4;
    s_ly = Sf.oy + 4;
}

}  // namespace nm

extern "C" size_t ui_stats_buffer_size(void) {
    return sizeof(uint16_t) * (nm::BAND_H * nm::BAND_W + nm::LBL_H * nm::LBL_W);
}

extern "C" void ui_stats_buffer(void* p) {
    nm::s_px = (uint16_t (*)[nm::BAND_W])p;
    nm::s_lpx = (uint16_t (*)[nm::LBL_W])((uint16_t*)p + nm::BAND_H * nm::BAND_W);
}

extern "C" void ui_osd_label(const char* msg) {
    using namespace nm;
    if (!s_lpx) return;                 // no PSRAM to spare (a 2 MB chip): no label
    snprintf(s_ltxt, sizeof s_ltxt, "%s", msg);
    s_lnew = true;                      // drawn after the next frame (ui_stats_frame)
}

// PICO-AMIGA: the menu's CPU-only buffers in PSRAM (ui.h).
extern "C" void ui_psram_scratch(void* p) {
    static_assert(AMIGA_OUT_W * 2 <= 1536 && 1536 + 17 * 48 <= UI_PSRAM_SCRATCH, "ui_psram_scratch layout");
    nm::gfxLineBuffer(p);
    nm::uiSetLabelsBuffer((uint8_t*)p + 1536);
}

extern "C" bool ui_stats_active(void) { return nm::s_px && nm::s_page != 0; }

// The hard disk's activity - or, on the CD32 (machine 4, machine.h: no IDE port),
// the CD drive's in the same shape: its sector as the block, four 512-byte
// blocks a sector for the rate.  The line then says CD, the icon is a disc (kCd).
static void diskStatus(amiga_ide_t& hd) {
    nm::s_is_cd = Config::machine == 4;
    if (!nm::s_is_cd) { amiga_ide_status(&hd); return; }
    amiga_cdst_t cd;
    amiga_cd_status(&cd);
    hd.present = cd.present;
    hd.op = cd.sectors ? 1 : 0;
    hd.busy = false;
    hd.lba = cd.lsn;
    hd.idle = cd.idle;
    hd.rd_blocks = cd.sectors * 4;
    hd.wr_blocks = 0;
}

extern "C" void ui_stats_toggle(void) {
    using namespace nm;
    if (!s_px) return;                  // no PSRAM to spare (a 2 MB chip): no band
    s_page = (uint8_t)((s_page + 1) % 3);
    s_frames = s_emu_sum = 0;
    s_t0 = time_us_32();
    amiga_get_profile(&s_prof, false);
    amiga_ide_t hd;
    diskStatus(hd);
    s_lines = 3;
    for (int i = 0; i < 3; i++) snprintf(s_l[i], sizeof s_l[i], "  --");
    s_disk[0] = 0;
    s_hd_blocks = hd.rd_blocks + hd.wr_blocks;
    s_hd_rate = 0;
    s_skips = 0;
    s_skipping = false;                 // not the last showing's
    s_dirty = true;
    s_bh = 0;
    updateOverlay();
}

extern "C" void ui_stats_row(void*, int row, amiga_row_t* r) {
    using namespace nm;
    const bool band = s_page && row >= s_by && row < s_by + s_bh;
    const bool lamp = s_lamp && row >= s_ly && row < s_ly + 8;
    const bool lbl = s_lbl && row >= s_lby && row < s_lby + LBL_H;
    if (!band && !lamp && !lbl) return;
    uint16_t* d = gfxRowToDirect(r);
    if (lbl) {
        const uint16_t* s = s_lpx[row - s_lby];
        for (int i = 0; i < s_lbw; i++) d[s_lbx + i] = s[i];
    }
    if (band) {
        const uint16_t* s = s_px[row - s_by];
        for (int i = 0; i < s_bw; i++) d[s_bx + i] = s[i];
    }
    if (lamp) {
        if (s_fd_on) {
            const char* g = kFloppy[row - s_ly];
            const uint16_t body = s_lamp_col;
            for (int i = 0; i < 8; i++) {
                const int x = s_lx + i;
                if (x < 0 || x >= AMIGA_FB_W || g[i] == '.') continue;
                d[x] = g[i] == 'B' ? body : 0xEEE;
            }
        }
        if (s_hd_on) {
            const char* g = (s_is_cd ? kCd : kHdd)[row - s_ly];
            const uint16_t body = s_hd_col;
            for (int i = 0; i < 8; i++) {
                const int x = s_lx - (s_fd_on ? 12 : 0) + i;   // the corner when the floppy's is off
                if (x < 0 || x >= AMIGA_FB_W || g[i] == '.') continue;
                d[x] = g[i] == 'B' ? body : g[i] == 'A' ? 0x2E2 : 0xEEE;
            }
        }
    }
}

// ticks per frame as "mm.m" milliseconds
static void ms(char* out, size_t n, const char* tag, uint64_t ticks, uint32_t frames) {
    const uint32_t us = (uint32_t)(ticks / (frames ? frames : 1) / board_cycles_per_us());
    snprintf(out, n, "%s%3u.%01u", tag, (unsigned)(us / 1000), (unsigned)(us % 1000 / 100));
}

// The summary's disk line: "DF0 TR40.1 SEC05 RD".
static void diskLine(const amiga_floppy_t& f, char* out, size_t n) {
    if (f.drive < 0) { snprintf(out, n, "DF- no disk access"); return; }
    char sec[4];
    if (f.sector < 11) snprintf(sec, sizeof sec, "%02u", (unsigned)f.sector);
    else snprintf(sec, sizeof sec, "--");
    snprintf(out, n, "DF%d T%02u.%u S%s %s", f.drive, (unsigned)f.cyl, (unsigned)f.side, sec,
             f.dma == 2 ? "WR" : f.dma == 1 ? "RD" : f.motor ? "ON" : "--");
}

// The summary's hard disk line: "HD 0012345 RD 640K".
static void hdLine(const amiga_ide_t& h, uint32_t rate, char* out, size_t n) {
    char r[8];
    const uint32_t k = rate / 1024;
    if (k < 1000) snprintf(r, sizeof r, "%3uK", (unsigned)k);
    else snprintf(r, sizeof r, "%u.%uM", (unsigned)(k / 1024), (unsigned)(k % 1024 * 10 / 1024));
    const bool on = h.busy || h.idle <= 10;
    snprintf(out, n, "%s %07u %s %s", nm::s_is_cd ? "CD" : "HD", (unsigned)(h.lba % 10000000u),
             on ? (h.op == 2 ? "WR" : "RD") : "--", r);
}

extern "C" void ui_stats_frame(uint32_t emu_us, bool skipped) {
    using namespace nm;
    amiga_floppy_t fl;
    amiga_floppy_status(&fl);
    amiga_ide_t hd;
    diskStatus(hd);
    // The icons: while the DMA (the transfer) runs and 10 frames after (track by
    // track reads leave short gaps; they should not blink through them).
    const bool fd = Config::disk_led && fl.drive >= 0 && fl.idle <= 10;
    const bool hdl = Config::disk_led && hd.present && hd.op && (hd.busy || hd.idle <= 10);
    if (fd) s_lamp_col = fl.wrote ? 0xE22 : 0x28F;
    if (hdl) s_hd_col = hd.op == 2 ? 0xE22 : 0x28F;
    s_fd_on = fd;
    s_hd_on = hdl;
    const bool lamp = fd || hdl;
    if (lamp != s_lamp) {
        if (lamp) placeLamp();
        s_lamp = lamp;
        updateOverlay();
    }
    if (s_lnew) {
        s_lnew = false;
        drawLabel();
        updateOverlay();
    } else if (s_lbl && time_us_32() - s_lt0 >= LBL_US) {
        s_lbl = false;
        updateOverlay();
    }
    if (!s_page) return;
    s_frames++;
    if (s_page == 1 && s_frames % 5 == 0) {
        // the drive that moved data last: the hard disk once it has, unless the
        // floppy's DMA is more recent
        char l[24];
        const bool use_hd = hd.present && hd.op && (fl.drive < 0 || hd.busy || hd.idle <= fl.idle);
        if (use_hd) hdLine(hd, s_hd_rate, l, sizeof l);
        else diskLine(fl, l, sizeof l);
        if (strcmp(l, s_disk)) { snprintf(s_disk, sizeof s_disk, "%s", l); snprintf(s_l[2], sizeof s_l[2], "%s", l); s_dirty = true; }
    }
    s_emu_sum += emu_us;
    s_skips += skipped;
    if (s_frames >= 25) {
        if (s_page == 1) s_skipping = s_skips != 0;
        const uint32_t drawn = s_frames - s_skips;
        s_skips = 0;
        const uint32_t now = time_us_32();
        const uint32_t avg = s_emu_sum / s_frames;
        const uint32_t pct = avg ? 2000000u / avg : 0;            // 20000 us = 100%
        const uint32_t fps10 = (uint32_t)((uint64_t)s_frames * 10000000u / (now - s_t0 ? now - s_t0 : 1));
        const uint32_t drawn10 = (uint32_t)((uint64_t)drawn * 10000000u / (now - s_t0 ? now - s_t0 : 1));
        // the hard disk's rate: blocks moved since the last refresh, over the wall clock
        const uint32_t blocks = hd.rd_blocks + hd.wr_blocks;
        s_hd_rate = (uint32_t)((uint64_t)(blocks - s_hd_blocks) * 512u * 1000000u / (now - s_t0 ? now - s_t0 : 1));
        s_hd_blocks = blocks;
        if (s_page == 1) {
            snprintf(s_l[0], sizeof s_l[0], "EMU %2u.%01ums %4u%%", (unsigned)(avg / 1000),
                     (unsigned)(avg % 1000 / 100), (unsigned)pct);
            snprintf(s_l[1], sizeof s_l[1], "FPS %2u.%01u/%u %3uM", (unsigned)(drawn10 / 10),
                     (unsigned)(drawn10 % 10), (unsigned)((fps10 + 5) / 10), (unsigned)Config::cpu_mhz);
        } else {
            amiga_profile_t p, now_p;
            amiga_get_profile(&now_p, false);
            for (int i = 0; i < AMIGA_PROF_COUNT; i++) p.ticks[i] = now_p.ticks[i] - s_prof.ticks[i];
            p.frames = now_p.frames - s_prof.frames;
            s_prof = now_p;
            char a[12], b[12];
            ms(a, sizeof a, "CPU", p.ticks[AMIGA_PROF_CPU], p.frames);
            ms(b, sizeof b, " REN", (uint64_t)p.ticks[AMIGA_PROF_RENDER] + p.ticks[AMIGA_PROF_BPL] + p.ticks[AMIGA_PROF_BPLRD] + p.ticks[AMIGA_PROF_CORE1], p.frames);
            snprintf(s_l[0], sizeof s_l[0], "%s%s", a, b);
            ms(a, sizeof a, "COP", p.ticks[AMIGA_PROF_COPPER], p.frames);
            ms(b, sizeof b, " BLT", p.ticks[AMIGA_PROF_BLIT], p.frames);
            snprintf(s_l[1], sizeof s_l[1], "%s%s", a, b);
            ms(a, sizeof a, "OTH", p.ticks[AMIGA_PROF_OTHER], p.frames);
            snprintf(s_l[2], sizeof s_l[2], "%s  %3uMHz", a, (unsigned)Config::cpu_mhz);
        }
        s_frames = s_emu_sum = 0;
        s_t0 = now;
        s_dirty = true;
    }
    if (s_dirty) {
        drawBand();
        s_dirty = false;
        updateOverlay();
    }
}
