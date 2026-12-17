// pico-amiga settings (Config.h).  The storage code is pico-speccy's
// (src/app/Config.cpp: NvsWriter, NvsLines, nvs_get_* / nvs_set_*), cut down to
// what pico-amiga needs: no profiles yet, no RAM fallback without a card.
#include "app/Config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include "ff.h"
#include "joymap.h"

using std::string;
using std::vector;

uint8_t  Config::secondJoy    = 0;
uint16_t Config::mouse_sens   = 256;
uint8_t  Config::mouse_swap   = 2;
bool     Config::CursorAsJoy  = true;
bool     Config::KeyAsMouse   = false;
uint8_t  Config::ui_theme     = 0;
bool     Config::ui_rounded   = true;
bool     Config::ui_vga_solid = true;
#ifndef CPU_MHZ
#define CPU_MHZ 378
#endif
uint16_t Config::cpu_mhz      = CPU_MHZ;
uint16_t Config::vreg_mv      = 1600;
uint16_t Config::max_flash_freq = 66;
#ifndef DBG_UART_DEFAULT
#define DBG_UART_DEFAULT 0
#endif
bool     Config::dbg_uart     = DBG_UART_DEFAULT;
bool     Config::pcprof       = false;
uint16_t Config::max_psram_freq = 166;
uint8_t  Config::audio_out    = 0;
uint8_t  Config::volume       = 16;
bool     Config::hdmi_audio   = true;
bool     Config::hdmi_capture = false;
uint8_t  Config::hdmi_vmode   = 0;      // VM_640x480_60: every display takes it, not all take 50 Hz
uint8_t  Config::vga_vmode    = 0;
uint8_t  Config::hpos         = 0;
bool     Config::vcentre      = false;
bool     Config::disk_led     = true;
bool     Config::frame_skip   = true;
uint8_t  Config::vga_colour   = 0;
uint8_t  Config::scanlines    = 0;
uint8_t  Config::crt_filter   = 0;
uint8_t  Config::audio_filter = 0;
uint8_t  Config::stereo_sep   = 100;
uint8_t  Config::drive_sound  = 0;
uint8_t  Config::floppy_speed = 4;
bool     Config::warp_load    = false;
bool     Config::warp         = false;
bool     Config::sd_high_speed = true;
uint8_t  Config::machine      = 0;
uint8_t  Config::a600_chip    = 1;
uint8_t  Config::fast_ram     = 0;
uint8_t  Config::chip_bus     = 1;
uint8_t  Config::diag_cpu     = 0;
std::string Config::kick      = "ks13";
std::string Config::kick_file = "/pico-amiga/kick.rom";
std::string Config::df0       = "";
std::string Config::hdf       = "";
std::string Config::hdf_raw   = "";
std::string Config::hdf2      = "";
std::string Config::hdf2_raw  = "";
std::string Config::cd        = "";
uint8_t  Config::joydef[14];
uint16_t Config::joykey[12];

// "3,4,1,..." <-> an array (the pad's and the keyboard's maps).
template <typename T> static void listGet(const std::string& s, T* out, int n) {
    const char* p = s.c_str();
    for (int i = 0; i < n && *p; i++) {
        out[i] = (T)strtoul(p, nullptr, 10);
        while (*p && *p != ',') p++;
        if (*p) p++;
    }
}
template <typename T> static std::string listPut(const T* v, int n) {
    std::string s;
    char b[8];
    for (int i = 0; i < n; i++) { snprintf(b, sizeof b, i ? ",%u" : "%u", (unsigned)v[i]); s += b; }
    return s;
}
bool     Config::df0_wp       = false;
uint8_t  Config::df0_disk     = 0;
uint8_t  Config::persist_slot = 1;
uint8_t  Config::drives       = 0;
bool     Config::loaded       = false;

// ---- reading -------------------------------------------------------------------------
// The parsed file: one buffer ('\n' -> '\0') plus a table of line starts.
struct NvsLines {
    string buf;
    vector<uint32_t> off;
    void split() {
        size_t start = 0;
        off.clear();
        for (size_t i = 0; i < buf.size(); ++i) {
            if (buf[i] == '\n') {
                buf[i] = '\0';
                off.push_back((uint32_t)start);
                start = i + 1;
            }
        }
        if (start < buf.size()) off.push_back((uint32_t)start);   // no trailing '\n'
    }
    bool read(FIL* f) {
        const FSIZE_t sz = f_size(f);
        buf.assign((size_t)sz, '\0');
        UINT br = 0;
        if (sz && (f_read(f, &buf[0], (UINT)sz, &br) != FR_OK || br != sz)) return false;
        split();
        return true;
    }
};

static bool nvs_get_str(const char* key, string& v, const NvsLines& sts) {
    const size_t kl = strlen(key);
    const char* base = sts.buf.c_str();
    for (uint32_t o : sts.off) {
        const char* s = base + o;
        if (strncmp(key, s, kl) == 0 && s[kl] == '=') {
            if (s[kl + 1] == '\0') return false;
            v = s + kl + 1;
            return true;
        }
    }
    return false;
}
static void nvs_get_b(const char* key, bool& v, const NvsLines& sts) {
    string t;
    if (nvs_get_str(key, t, sts)) v = (t == "true");
}
static void nvs_get_u8(const char* key, uint8_t& v, const NvsLines& sts) {
    string t;
    if (nvs_get_str(key, t, sts)) v = (uint8_t)atoi(t.c_str());
}
static void nvs_get_u16(const char* key, uint16_t& v, const NvsLines& sts) {
    string t;
    if (nvs_get_str(key, t, sts)) v = (uint16_t)atoi(t.c_str());
}

void Config::load() {
    FIL f;
    if (f_open(&f, STORAGE_NVS, FA_READ) != FR_OK) return;   // no file yet: defaults
    NvsLines sts;
    const bool ok = sts.read(&f);
    f_close(&f);
    if (!ok) return;
    loaded = true;
    nvs_get_u8 ("joy2",          secondJoy,    sts);
    nvs_get_u16("mouse_sens",    mouse_sens,   sts);
    nvs_get_u8 ("mouse_swap",    mouse_swap,   sts);
    nvs_get_b  ("cursor_as_joy", CursorAsJoy,  sts);
    nvs_get_b  ("key_as_mouse",  KeyAsMouse,   sts);
    nvs_get_u8 ("ui_theme",      ui_theme,     sts);
    nvs_get_b  ("ui_rounded",    ui_rounded,   sts);
    nvs_get_b  ("ui_vga_solid",  ui_vga_solid, sts);
    nvs_get_u16("cpu_mhz",       cpu_mhz,      sts);
    {   // "1_60" = 1.60 V; anything not on the menu's list keeps the default
        string vv;
        if (nvs_get_str("vreq_voltage", vv, sts) && vv.size() == 4 && vv[1] == '_') {
            const int mv = (vv[0] - '0') * 1000 + atoi(vv.c_str() + 2) * 10;
            if (mv >= 1150 && mv <= 1800) vreg_mv = (uint16_t)mv;
        }
    }
    nvs_get_u16("max_flash_freq", max_flash_freq, sts);
    nvs_get_u16("max_psram_freq", max_psram_freq, sts);
    nvs_get_u8 ("audio_out",     audio_out,    sts);
    nvs_get_b  ("dbg_uart",      dbg_uart,     sts);
    nvs_get_u8 ("volume",        volume,       sts);
    nvs_get_b  ("hdmi_audio",    hdmi_audio,   sts);
    nvs_get_b  ("hdmi_capture",  hdmi_capture, sts);
    if (cpu_mhz != 252 && cpu_mhz != 378 && cpu_mhz != 504 && cpu_mhz != 540) cpu_mhz = CPU_MHZ;
    // 540 MHz needs 1.80 V (pico-speccy, hw 2026-10-08: SRAM corruption at 1.60-1.70 V).
    if (cpu_mhz == 540 && vreg_mv < 1800) vreg_mv = 1800;
    if (volume > 16) volume = 16;
    if (audio_out > 3) audio_out = 0;
    if (max_flash_freq < 33 || max_flash_freq > 166) max_flash_freq = 66;
    if (max_flash_freq > 133) max_flash_freq = 133;   // 166 left the menu (168 MHz at 504 does not read)
    if (max_psram_freq < 66 || max_psram_freq > 166) max_psram_freq = 166;
    nvs_get_u8 ("machine",       machine,      sts);
    nvs_get_u8 ("a600_chip",     a600_chip,    sts);
    if (a600_chip != 2) a600_chip = 1;
    nvs_get_u8 ("fast_ram",      fast_ram,     sts);
    if (fast_ram != 1 && fast_ram != 2 && fast_ram != 4) fast_ram = 0;
    nvs_get_u8 ("chip_bus",      chip_bus,     sts);
    if (chip_bus > 3) chip_bus = 1;
    nvs_get_u8 ("diag_cpu",      diag_cpu,     sts);
    if (diag_cpu > 1) diag_cpu = 0;
    if (machine > 4) machine = 0;                 // machine.h MACHINE_COUNT
    nvs_get_str("kick",          kick,         sts);
    nvs_get_str("kick_file",     kick_file,    sts);
    if (kick_file.empty()) kick_file = "/pico-amiga/kick.rom";
    if (!nvs_get_str("df0",      df0,          sts)) df0.clear();
    nvs_get_b  ("df0_wp",        df0_wp,       sts);
    if (!nvs_get_str("hdf",      hdf,          sts)) hdf.clear();
    if (!nvs_get_str("hdf_raw",  hdf_raw,      sts)) hdf_raw.clear();
    if (!nvs_get_str("hdf2",     hdf2,         sts)) hdf2.clear();
    if (!nvs_get_str("hdf2_raw", hdf2_raw,     sts)) hdf2_raw.clear();
    if (!nvs_get_str("cd",       cd,           sts)) cd.clear();
    joymap_pad_defaults(joydef);
    joymap_key_defaults(joykey);
    {
        std::string m;
        if (nvs_get_str("joydef", m, sts)) listGet(m, joydef, 14);
        if (nvs_get_str("joykeys", m, sts)) listGet(m, joykey, 12);
        for (uint8_t& a : joydef) if (a >= JOY_ACTIONS) a = JOY_A_NONE;
    }
    nvs_get_u8 ("df0_disk",      df0_disk,     sts);
    nvs_get_u8 ("persist_slot",  persist_slot, sts);
    if (persist_slot < 1 || persist_slot > 40) persist_slot = 1;
    nvs_get_u8 ("drives",        drives,       sts);
    if (drives > 4) drives = 0;
    nvs_get_u8 ("hdmi_vmode",    hdmi_vmode,   sts);
    nvs_get_u8 ("vga_vmode",     vga_vmode,    sts);
    nvs_get_u8 ("hpos",          hpos,         sts);
    if (hpos > 1) hpos = 0;
    nvs_get_b  ("vcentre",       vcentre,      sts);
    nvs_get_b  ("disk_led",      disk_led,     sts);
    nvs_get_b  ("frame_skip",    frame_skip,   sts);
    nvs_get_u8 ("vga_colour",    vga_colour,   sts);
    if (vga_colour > 3) vga_colour = 0;
    nvs_get_b  ("sd_high_speed", sd_high_speed, sts);
    nvs_get_u8 ("scanlines",     scanlines,    sts);
    if (scanlines > 2) scanlines = 0;
    nvs_get_u8 ("crt_filter",    crt_filter,   sts);
    if (crt_filter > 6) crt_filter = 0;
    nvs_get_u8 ("audio_filter",  audio_filter, sts);
    if (audio_filter > 3) audio_filter = 0;
    nvs_get_u8 ("stereo_sep",    stereo_sep,   sts);
    if (stereo_sep > 100) stereo_sep = 100;
    nvs_get_u8 ("drive_sound",   drive_sound,  sts);
    if (drive_sound > 3) drive_sound = 0;
    nvs_get_u8 ("floppy_speed",  floppy_speed, sts);
    if (floppy_speed != 1 && floppy_speed != 2 && floppy_speed != 8) floppy_speed = 4;
    nvs_get_b  ("warp_load",     warp_load,    sts);
}

// ---- writing -------------------------------------------------------------------------
// Streams key=value lines straight to the file; the config is never built in one
// heap string.
struct NvsWriter {
    FIL* f = nullptr;
    bool ok = true;
    void write(const char* s, size_t n) {
        UINT bw;
        if (f_write(f, s, (UINT)n, &bw) != FR_OK || bw != n) ok = false;
    }
};
static void nvs_set_str(NvsWriter& buf, const char* name, const char* val) {
    buf.write(name, strlen(name));
    buf.write("=", 1);
    buf.write(val, strlen(val));
    buf.write("\n", 1);
}
static void nvs_set_i(NvsWriter& buf, const char* name, int val) {
    char t[16]; snprintf(t, sizeof(t), "%d", val);
    nvs_set_str(buf, name, t);
}
static void nvs_set_b(NvsWriter& buf, const char* name, bool val) {
    nvs_set_str(buf, name, val ? "true" : "false");
}

static bool mkdir_parents(const char* path) {
    char p[128];
    snprintf(p, sizeof p, "%s", path);
    for (char* s = p + 1; ; s++) {
        const bool end = !*s;
        if (*s == '/' || end) {
            const char c = *s;
            *s = '\0';
            FRESULT r = f_mkdir(p);
            if (r != FR_OK && r != FR_EXIST) return false;
            *s = c;
        }
        if (end) return true;
    }
}

bool Config::save() {
    if (!loaded) {
        // Never overwrite a file this session could not read with defaults.
        FILINFO fi;
        if (f_stat(STORAGE_NVS, &fi) == FR_OK) return false;
    }
    if (!mkdir_parents(CONFIG_DIR_BOARD)) return false;
    static const char* tmp = STORAGE_NVS ".tmp";
    FIL f;
    if (f_open(&f, tmp, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
    NvsWriter buf;
    buf.f = &f;
    nvs_set_i(buf, "joy2",          secondJoy);
    nvs_set_i(buf, "mouse_sens",    mouse_sens);
    nvs_set_i(buf, "mouse_swap",    mouse_swap);
    nvs_set_b(buf, "cursor_as_joy", CursorAsJoy);
    nvs_set_b(buf, "key_as_mouse",  KeyAsMouse);
    nvs_set_i(buf, "ui_theme",      ui_theme);
    nvs_set_b(buf, "ui_rounded",    ui_rounded);
    nvs_set_b(buf, "ui_vga_solid",  ui_vga_solid);
    nvs_set_i(buf, "cpu_mhz",       cpu_mhz);
    {
        char vv[8];
        snprintf(vv, sizeof vv, "%d_%02d", vreg_mv / 1000, vreg_mv % 1000 / 10);
        nvs_set_str(buf, "vreq_voltage", vv);
    }
    nvs_set_i(buf, "max_flash_freq", max_flash_freq);
    nvs_set_i(buf, "max_psram_freq", max_psram_freq);
    nvs_set_i(buf, "audio_out",     audio_out);
    nvs_set_b(buf, "dbg_uart",      dbg_uart);
    nvs_set_i(buf, "volume",        volume);
    nvs_set_b(buf, "hdmi_audio",    hdmi_audio);
    nvs_set_b(buf, "hdmi_capture",  hdmi_capture);
    nvs_set_i(buf, "machine",       machine);
    nvs_set_i(buf, "a600_chip",     a600_chip);
    nvs_set_i(buf, "fast_ram",      fast_ram);
    nvs_set_i(buf, "chip_bus",      chip_bus);
    nvs_set_i(buf, "diag_cpu",      diag_cpu);
    nvs_set_str(buf, "kick",        kick.c_str());
    nvs_set_str(buf, "kick_file",   kick_file.c_str());
    nvs_set_str(buf, "df0",         df0.c_str());
    nvs_set_b(buf, "df0_wp",        df0_wp);
    nvs_set_str(buf, "hdf",         hdf.c_str());
    nvs_set_str(buf, "hdf_raw",     hdf_raw.c_str());
    nvs_set_str(buf, "hdf2",        hdf2.c_str());
    nvs_set_str(buf, "hdf2_raw",    hdf2_raw.c_str());
    nvs_set_str(buf, "cd",          cd.c_str());
    nvs_set_str(buf, "joydef",      listPut(joydef, 14).c_str());
    nvs_set_str(buf, "joykeys",     listPut(joykey, 12).c_str());
    nvs_set_i(buf, "df0_disk",      df0_disk);
    nvs_set_i(buf, "persist_slot",  persist_slot);
    nvs_set_i(buf, "drives",        drives);
    nvs_set_i(buf, "hdmi_vmode",    hdmi_vmode);
    nvs_set_i(buf, "vga_vmode",     vga_vmode);
    nvs_set_i(buf, "hpos",          hpos);
    nvs_set_b(buf, "vcentre",       vcentre);
    nvs_set_b(buf, "disk_led",      disk_led);
    nvs_set_b(buf, "frame_skip",    frame_skip);
    nvs_set_i(buf, "vga_colour",    vga_colour);
    nvs_set_b(buf, "sd_high_speed", sd_high_speed);
    nvs_set_i(buf, "scanlines",     scanlines);
    nvs_set_i(buf, "crt_filter",    crt_filter);
    nvs_set_i(buf, "audio_filter",  audio_filter);
    nvs_set_i(buf, "stereo_sep",    stereo_sep);
    nvs_set_i(buf, "drive_sound",   drive_sound);
    nvs_set_i(buf, "floppy_speed",  floppy_speed);
    nvs_set_b(buf, "warp_load",     warp_load);
    // f_sync before the rename, so a stalled card cannot leave a half-written file
    // under the real name.
    const FRESULT sy = buf.ok ? f_sync(&f) : FR_DISK_ERR;
    f_close(&f);
    if (!buf.ok || sy != FR_OK) { f_unlink(tmp); return false; }
    FRESULT rn = f_rename(tmp, STORAGE_NVS);
    if (rn == FR_EXIST) {
        f_unlink(STORAGE_NVS);
        rn = f_rename(tmp, STORAGE_NVS);
    }
    if (rn != FR_OK) return false;
    loaded = true;
    return true;
}

// ---- the unconfirmed video mode --------------------------------------------------------
#define VMODE_PENDING CONFIG_DIR_BOARD "/vmode_pending.nvs"

void Config::savePendingVideoMode() {
    if (!mkdir_parents(CONFIG_DIR_BOARD)) return;
    FIL f;
    if (f_open(&f, VMODE_PENDING, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return;
    NvsWriter buf;
    buf.f = &f;
    nvs_set_i(buf, "hdmi_vmode", hdmi_vmode);
    nvs_set_i(buf, "vga_vmode",  vga_vmode);
    f_close(&f);
}

bool Config::loadPendingVideoMode(uint8_t& hdmi_vm, uint8_t& vga_vm) {
    FIL f;
    if (f_open(&f, VMODE_PENDING, FA_READ) != FR_OK) return false;
    NvsLines sts;
    const bool ok = sts.read(&f);
    f_close(&f);
    if (!ok) return false;
    nvs_get_u8("hdmi_vmode", hdmi_vm, sts);
    nvs_get_u8("vga_vmode",  vga_vm,  sts);
    return true;
}

void Config::clearPendingVideoMode() { f_unlink(VMODE_PENDING); }

// ---- the clocks on trial -----------------------------------------------------------------
#define CLOCKS_TRY CONFIG_DIR_BOARD "/clocks_try.nvs"
#define CLOCKS_OK  CONFIG_DIR_BOARD "/clocks_ok.nvs"

static bool s_clocks_trial;

static void clocks_sig(char* s, size_t n) {
    snprintf(s, n, "%u,%u,%u,%u", (unsigned)Config::cpu_mhz, (unsigned)Config::vreg_mv,
             (unsigned)Config::max_flash_freq, (unsigned)Config::max_psram_freq);
}

static bool clocks_file_is(const char* path, const char* sig) {
    FIL f;
    char b[32];
    UINT got = 0;
    if (f_open(&f, path, FA_READ) != FR_OK) return false;
    f_read(&f, b, sizeof b - 1, &got);
    f_close(&f);
    b[got] = 0;
    return !strcmp(b, sig);
}

static bool clocks_file_write(const char* path, const char* sig) {
    FIL f;
    UINT put = 0;
    if (!mkdir_parents(CONFIG_DIR_BOARD)) return false;
    if (f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
    f_write(&f, sig, (UINT)strlen(sig), &put);
    return f_close(&f) == FR_OK && put == strlen(sig);
}

bool Config::clocksTrialBegin() {
    char sig[32];
    FILINFO fi;
    clocks_sig(sig, sizeof sig);
    s_clocks_trial = false;
    if (f_stat(CLOCKS_TRY, &fi) == FR_OK) {      // the last boot never took it back
        f_unlink(CLOCKS_TRY);
        return true;
    }
    if (clocks_file_is(CLOCKS_OK, sig)) return false;   // known good: no writes on a usual boot
    s_clocks_trial = clocks_file_write(CLOCKS_TRY, sig);
    return false;
}

void Config::clocksTrialEnd() {
    if (!s_clocks_trial) return;
    s_clocks_trial = false;
    char sig[32];
    clocks_sig(sig, sizeof sig);
    clocks_file_write(CLOCKS_OK, sig);
    f_unlink(CLOCKS_TRY);
}
