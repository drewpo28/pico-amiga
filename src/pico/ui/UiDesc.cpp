// pico-amiga — the right pane's "Description" block (UiDesc.h): Video > Output > Mode
// tells the refresh and how much of the picture a mode shows; every other
// option draws no block.
#include "UiDesc.h"

#include <stdio.h>
#include <string.h>

#include "UiStage.h"
#include "ui.h"
#include "amiga.h"
#include "machine.h"
#include "app/Config.h"
#include "roms.h"
extern "C" {
#include "video.h"
}

namespace nm {

static int addLine(DescLine* out, int n, int max, uint8_t kind, const char* label,
                   const char* value, uint8_t state) {
    if (n >= max) return n;
    out[n].kind  = kind;
    out[n].state = state;
    snprintf(out[n].label, sizeof(out[n].label), "%s", label);
    snprintf(out[n].value, sizeof(out[n].value), "%s", value ? value : "");
    return n + 1;
}

static int sub(DescLine* out, int n, int max, const char* name, const char* now, uint8_t st) {
    return addLine(out, n, max, DESC_SUB, name, now, st);
}
static int rule(DescLine* out, int n, int max, const char* text) {
    return addLine(out, n, max, DESC_RULE, text, "", DESC_PLAIN);
}

// 50 Hz is the Amiga's own rate, and not every display takes it; 60 Hz every
// display does, but shows the emulator's 50 frames a second with judder and a
// cut that moves down the screen (the pacing of video_*.c). The picture: the
// framebuffer is 360 x 288 (the 320 x 256 standard screen and its overscan); a
// mode under 576 lines shows 240 of them, one under 720 pixels 320 columns.
static int describeVideoMode(int32_t vm, DescLine* out, int max) {
    video_timing_t t;
    if (!video_mode_timing((int)vm, video_out(), (int)Stage::get(SET_CPU_MHZ), &t)) return 0;
    video_window_t w;
    video_mode_window(&t, 0, &w);
    char buf[20];
    int n = 0;
    snprintf(buf, sizeof buf, "%u Hz", t.hz);
    n = sub(out, n, max, "Refresh", buf, t.hz == 50 ? DESC_PLAIN : DESC_OK);
    if (t.hz == 50) {
        n = rule(out, n, max, "The Amiga's own: smooth");
        n = rule(out, n, max, "Some displays refuse it");
    } else {
        n = rule(out, n, max, vm == VM_640x480_60 ? "Every display takes it" : "Most displays take it");
        n = rule(out, n, max, "50 Amiga frames judder");
        n = rule(out, n, max, "and a cut moves down");
    }
    const bool whole = w.cols == AMIGA_FB_W && w.rows == AMIGA_FB_H;
    snprintf(buf, sizeof buf, "%dx%d", w.cols, w.rows);
    n = sub(out, n, max, "Picture", buf, whole ? DESC_OK : DESC_BAD);
    if (whole) {
        n = rule(out, n, max, w.x || w.y ? "All of it, framed" : "All of it");
    } else {
        char cut[24];
        snprintf(cut, sizeof cut, "%d of 256 lines cut", 256 - w.rows);
        n = rule(out, n, max, cut);
        n = rule(out, n, max, w.cols == AMIGA_FB_W ? "Side overscan kept" : "No side overscan");
    }
    return n;
}

// Devices > Floppy drives > DFn: what the row under the cursor does, and what to know
// about the disk (nothing is read from it here: that is "Enter: what is on it").
static int describeDrive(int d, int32_t tag, DescLine* out, int max) {
    const bool dms = machine_disk_dms(d), ro = machine_disk_ro(d);
    int n = 0;
    char buf[24];
    switch (tag) {
    case DRV_T_INFO:
        n = sub(out, n, max, "Image", dms ? "DMS" : "ADF", DESC_PLAIN);
        if (dms) { n = rule(out, n, max, "Unpacked into PSRAM,"); n = rule(out, n, max, "read-only"); }
        else     n = rule(out, n, max, ro ? "Read-only" : "Saves go to the file");
        n = rule(out, n, max, "Enter: what is on it");
        break;
    case DRV_T_INSERT:
        n = sub(out, n, max, "Takes", d == 0 ? "ADF, DMS, .m3u" : "ADF, DMS", DESC_PLAIN);
        if (d == 0) {
            n = rule(out, n, max, ".m3u: a disk set,");
            n = rule(out, n, max, "Ctrl+F12 swaps them");
        } else {
            n = rule(out, n, max, "A disk set goes to DF0");
        }
        break;
    case DRV_T_EJECT:
        if (d == 0 && machine_set_count() > 1) n = rule(out, n, max, "Ends the disk set");
        n = rule(out, n, max, dms || ro ? "Nothing was written" : "Its writes are saved");
        break;
    case DRV_T_WP:
        n = sub(out, n, max, "Write protect", ro ? "On" : "Off", ro ? DESC_BAD : DESC_OK);
        n = rule(out, n, max, "On: the Amiga cannot");
        n = rule(out, n, max, "write to the disk");
        n = rule(out, n, max, dms ? "A DMS is always On" : "Game saves need Off");
        break;
    default:                                          // a disk of DF0's set
        if (tag < 0 || tag >= machine_set_count()) break;
        snprintf(buf, sizeof buf, "%d of %d", (int)tag + 1, machine_set_count());
        n = sub(out, n, max, "Disk set", buf, DESC_PLAIN);
        for (int k = 1; k < machine_drives(); k++)
            if (!strcmp(machine_disk(k), machine_set_disk((int)tag))) {
                snprintf(buf, sizeof buf, "Now in DF%d", k);
                n = rule(out, n, max, buf);
            }
        n = rule(out, n, max, tag == machine_set_index() ? "In DF0 now" : "Enter puts it in DF0");
        break;
    }
    return n;
}

// Devices > Hard disk > Master / Slave: what the drive holds (the row is its name
// alone: the pane is ~24 glyphs), and what the verbs do.
static int describeHard(int u, int32_t tag, DescLine* out, int max) {
    int n = 0;
    const bool in = *machine_hdf(u) != 0;
    switch (tag) {
    case DRV_T_INFO:
        if (!in) break;
        n = sub(out, n, max, machine_hdf_is_raw(u) ? "SD partition" : "Image", "", DESC_PLAIN);
        n = rule(out, n, max, machine_hdf_kind(u));
        n = rule(out, n, max, machine_hdf_ro(u) ? "Read-only" : "Writable");
        if (strcmp(machine_hdf_kind(u), "RDB") && strcmp(machine_hdf_kind(u), "Amiga partition"))
            n = rule(out, n, max, "Workbench shows no icon");
        break;
    case DRV_T_INSERT:
        n = sub(out, n, max, "Takes", u ? "HDF" : "HDF, LHA", DESC_PLAIN);
        n = rule(out, n, max, "or a partition of the");
        n = rule(out, n, max, "SD card");
        n = rule(out, n, max, "The Amiga restarts");
        break;
    case DRV_T_EJECT:
        n = rule(out, n, max, "The Amiga restarts");
        break;
    default: break;
    }
    return n;
}

// Devices > CD drive (the CD32).
static int describeCd(int32_t tag, DescLine* out, int max) {
    int n = 0;
    switch (tag) {
    case DRV_T_INFO:
        n = sub(out, n, max, "CD image", "", DESC_PLAIN);
        n = rule(out, n, max, "Read-only");
        break;
    case DRV_T_INSERT:
        n = sub(out, n, max, "Takes", "ISO, CUE", DESC_PLAIN);
        n = rule(out, n, max, "A .cue with its track");
        n = rule(out, n, max, "files beside it");
        n = rule(out, n, max, "The CD32 restarts");
        break;
    case DRV_T_EJECT:
        n = rule(out, n, max, "The drive is empty");
        break;
    default: break;
    }
    return n;
}

// Devices > Floppy drives > Drives.
static int describeDrives(int32_t v, DescLine* out, int max) {
    int n = 0;
    if (v == 0) {
        n = rule(out, n, max, "One per disk of an .m3u");
        n = rule(out, n, max, "set (up to 4), else one");
        n = rule(out, n, max, "#DRIVES:n in it: n");
    }
    n = sub(out, n, max, "Kickstart", "", DESC_PLAIN);
    n = rule(out, n, max, "Finds drives at reset:");
    n = rule(out, n, max, "a change resets it");
    n = rule(out, n, max, "Each drive takes memory");
    n = rule(out, n, max, "(Dune II: 1 or 2)");
    return n;
}

// Video > Picture > Position: it moves a window narrower than the picture
// (640x480's 320 columns); wider modes show all 360.
static int describePosition(int32_t v, DescLine* out, int max) {
    int n = 0;
    if (v == 0) {
        n = rule(out, n, max, "The standard 320 px");
        n = rule(out, n, max, "screen in the middle");
    } else {
        n = rule(out, n, max, "12 more columns on the");
        n = rule(out, n, max, "left: for games that");
        n = rule(out, n, max, "draw into the overscan");
    }
    video_timing_t t;
    if (video_mode_timing((int)Stage::get(SET_VIDEO_MODE), video_out(), (int)Stage::get(SET_CPU_MHZ), &t)) {
        video_window_t w;
        video_mode_window(&t, 0, &w);
        if (w.cols == AMIGA_FB_W) {
            n = sub(out, n, max, "This mode", "no effect", DESC_DIM);
            n = rule(out, n, max, "it shows the full width");
        }
    }
    return n;
}

static int describeOnOff(uint16_t setting, int32_t v, DescLine* out, int max) {
    int n = 0;
    switch (setting) {
    case SET_VCENTRE:
        if (v) {
            n = rule(out, n, max, "A picture shorter than");
            n = rule(out, n, max, "the screen (200 lines,");
            n = rule(out, n, max, "NTSC-style) centred");
        } else {
            n = rule(out, n, max, "Short pictures at the");
            n = rule(out, n, max, "top, as on a PAL TV");
        }
        break;
    case SET_DISK_LED:
        n = rule(out, n, max, v ? "A floppy icon top right" : "No icon");
        if (v) n = rule(out, n, max, "while a drive works");
        break;
    case SET_CHIP_BUS:
        if (v == 1) {
            n = rule(out, n, max, "The 68EC020 waits for");
            n = rule(out, n, max, "chip RAM as a stock");
            n = rule(out, n, max, "A1200 does: cheapest");
        } else if (v == 2) {
            n = rule(out, n, max, "Its instruction cache");
            n = rule(out, n, max, "counted: a faster CPU,");
            n = rule(out, n, max, "a third more work");
        } else {
            n = rule(out, n, max, "Full speed, as with");
            n = rule(out, n, max, "fast RAM: twice the work");
        }
        break;
    case SET_FAST_RAM:
        if (v) {
            n = rule(out, n, max, "For WHDLoad and games");
            n = rule(out, n, max, "that need the memory;");
            n = rule(out, n, max, "demos run better");
            n = rule(out, n, max, "without it");
        } else {
            n = rule(out, n, max, "None, as it came:");
            n = rule(out, n, max, "best for demos");
        }
        break;
    case SET_FRAME_SKIP:
        if (v) {
            n = rule(out, n, max, "A frame after one that");
            n = rule(out, n, max, "overran is not drawn:");
            n = rule(out, n, max, "full speed, fewer pictures");
        } else {
            n = rule(out, n, max, "Every frame drawn; heavy");
            n = rule(out, n, max, "scenes run in slow motion");
        }
        break;
    case SET_HDMI_CAPTURE:
        if (v) {
            n = rule(out, n, max, "Simpler HDMI signal for");
            n = rule(out, n, max, "USB capture cards that");
            n = rule(out, n, max, "show noise (MS2130)");
        } else {
            n = rule(out, n, max, "Best for TVs and");
            n = rule(out, n, max, "monitors");
        }
        n = sub(out, n, max, "Applies", "after a reboot", DESC_PLAIN);
        break;
    }
    return n;
}

// Machine: what a built-in Kickstart is good for (value: the ROM's index, +200
// x the machine: 200 the A500+ row, 400 the A600's; 100 + that = a file from the card).
static int describeKick(int32_t v, DescLine* out, int max) {
    if (v < 0 || v % 200 >= 100) return 0;
    const int m = v / 200;
    const bool cpu020 = v % 200 >= 50;                 // DiagROM's second row (UiStage's KICK_020)
    const unsigned i = (unsigned)(v % 200) - (cpu020 ? 50 : 0);
    if (i >= builtin_rom_count) return 0;
    const char* id = builtin_roms[i].id;
    int n = 0;
    if (!strcmp(id, "diag")) {
        n = sub(out, n, max, "A500", cpu020 ? "OCS, 68EC020" : "OCS, 68000", DESC_PLAIN);
        n = rule(out, n, max, "Hardware test: memory,");
        n = rule(out, n, max, "chips, keyboard, audio");
        n = rule(out, n, max, "(not a Kickstart)");
        n = rule(out, n, max, "A change restarts it");
        return n;
    }
    static const char* const kSub[] = { "OCS, 512K+512K", "ECS, 1 MB chip", "ECS, 1 MB, IDE", "AGA, 2 MB, IDE", "AGA, 2 MB, CD" };
    const bool a601 = m == MACHINE_A600 && Config::a600_chip == 2 && machine_a600_2mb_ok();
    n = sub(out, n, max, machine_model_name(m), a601 ? "ECS, 2 MB, IDE" : m < 5 ? kSub[m] : "", DESC_PLAIN);
    if (!strcmp(id, "ks12"))       { n = rule(out, n, max, "For old games that"); n = rule(out, n, max, "do not run on 1.3"); }
    else if (!strcmp(id, "ks13"))  { n = rule(out, n, max, "The A500's own: most"); n = rule(out, n, max, "games expect it"); }
    else if (!strcmp(id, "ks204")) { n = rule(out, n, max, "The A500+'s own;"); n = rule(out, n, max, "Workbench 2.0"); }
    else if (!strcmp(id, "ks205")) { n = rule(out, n, max, "The A600's; Workbench"); n = rule(out, n, max, "2.05"); }
    else if (!strcmp(id, "ks31"))  { n = rule(out, n, max, "Workbench 3.1; some"); n = rule(out, n, max, "old games fail on it"); }
    else if (!strcmp(id, "ks31a12")) { n = rule(out, n, max, "The A1200's 3.1;"); n = rule(out, n, max, "AGA, 68EC020"); }
    else if (!strcmp(id, "ks30a12")) { n = rule(out, n, max, "The A1200's own 3.0;"); n = rule(out, n, max, "AGA, 68EC020"); }
    else if (!strcmp(id, "ks31cd32")) { n = rule(out, n, max, "The CD32's 3.1 with its"); n = rule(out, n, max, "extended ROM; boots a"); n = rule(out, n, max, "disc (Devices > CD)"); }
    n = rule(out, n, max, "A change restarts it");
    return n;
}

static int describeOther(uint16_t setting, int32_t v, DescLine* out, int max) {
    int n = 0;
    switch (setting) {
    case SET_SCANLINES:
        if (v) {
            n = rule(out, n, max, "Every other line darker,");
            n = rule(out, n, max, "as on a CRT; interlaced");
            n = rule(out, n, max, "screens are left alone");
        } else {
            n = rule(out, n, max, "Each Amiga line shown");
            n = rule(out, n, max, "twice, the same");
        }
        break;
    case SET_CRT_FILTER:
        if (!v) {
            n = rule(out, n, max, "The picture as it is");
        } else {
            n = rule(out, n, max, "A tube's colours and");
            n = rule(out, n, max, v <= 3 ? "soft phosphor stripes" : "a two-column grille");
            n = rule(out, n, max, "With Scanlines: a dot");
            n = rule(out, n, max, "mask. Darker; costs");
            n = rule(out, n, max, "the video core time");
        }
        break;
    case SET_AUDIO_FILTER:
        switch (v) {
        case 0: n = rule(out, n, max, "The A500's on A500,");
                n = rule(out, n, max, "A500+ and A600, the");
                n = rule(out, n, max, "A1200's on AGA"); break;
        case 1: n = rule(out, n, max, "Always a soft treble,");
                n = rule(out, n, max, "duller still when the");
                n = rule(out, n, max, "power LED is bright"); break;
        case 2: n = rule(out, n, max, "Bright; duller when");
                n = rule(out, n, max, "the power LED is on"); break;
        case 3: n = rule(out, n, max, "No filter: the sharpest,");
                n = rule(out, n, max, "with the most aliasing"); break;
        }
        break;
    case SET_STEREO_SEP:
        if (v == 100) {
            n = rule(out, n, max, "Channels 0 and 3 left,");
            n = rule(out, n, max, "1 and 2 right, as the");
            n = rule(out, n, max, "Amiga: hard on headphones");
        } else if (v) {
            n = rule(out, n, max, "Each side takes some of");
            n = rule(out, n, max, "the other: easier on");
            n = rule(out, n, max, "headphones");
        } else {
            n = rule(out, n, max, "Both sides the same");
        }
        break;
    case SET_DRIVE_SOUND:
        if (v) {
            n = rule(out, n, max, "Floppy steps click, its");
            n = rule(out, n, max, "motor hums; a hard");
            n = rule(out, n, max, "disk's heads tick;");
            n = rule(out, n, max, "silent in warp");
        } else {
            n = rule(out, n, max, "The drives are silent");
        }
        break;
    case SET_FLOPPY_SPEED:
        if (v == 1) {
            n = rule(out, n, max, "As a real drive: every");
            n = rule(out, n, max, "loader works, slowly");
        } else if (v == 8) {
            n = rule(out, n, max, "Fastest; a loader that");
            n = rule(out, n, max, "times the drive may");
            n = rule(out, n, max, "fail: then try 4x");
        } else {
            n = rule(out, n, max, "A faster transfer, the");
            n = rule(out, n, max, "drive's timing kept");
        }
        break;
    case SET_WARP_LOAD:
        if (v) {
            n = rule(out, n, max, "While a drive's motor");
            n = rule(out, n, max, "runs: as fast as the");
            n = rule(out, n, max, "board goes, no sound");
        } else {
            n = rule(out, n, max, "Loading at the Amiga's");
            n = rule(out, n, max, "own pace");
        }
        break;
    case SET_VGA_COLOUR:
        switch (v) {
        case 0: n = rule(out, n, max, "2x2 dither: smooth");
                n = rule(out, n, max, "gradients, a visible");
                n = rule(out, n, max, "dot pattern"); break;
        case 1: n = rule(out, n, max, "Checkerboard only: a");
                n = rule(out, n, max, "finer pattern, fewer");
                n = rule(out, n, max, "shades"); break;
        case 3: n = rule(out, n, max, "Every Amiga shade its");
                n = rule(out, n, max, "own, over 2x2 pixels:");
                n = rule(out, n, max, "a coarser pattern"); break;
        case 2: n = rule(out, n, max, "64 colours, no pattern;");
                n = rule(out, n, max, "gradients show steps"); break;
        }
        break;
    case SET_AUDIO_OUT:
        switch (v) {
        case 0: n = rule(out, n, max, "An I2S DAC if one is");
                n = rule(out, n, max, "found, else PWM"); break;
        case 1: n = rule(out, n, max, "The board's audio pins");
                n = rule(out, n, max, "(an RC filter on them)"); break;
        case 2: n = rule(out, n, max, "An I2S DAC (PCM5102)"); break;
        case 3: n = rule(out, n, max, "Sound in the HDMI");
                n = rule(out, n, max, "signal only (not for");
                n = rule(out, n, max, "a DVI monitor)"); break;
        }
        n = sub(out, n, max, "Applies", "after a reboot", DESC_PLAIN);
        break;
    case SET_CPU_MHZ:
        n = sub(out, n, max, "Speed", v >= 504 ? "full" : "not guaranteed", v >= 504 ? DESC_OK : DESC_BAD);
        if (v < 504) { n = rule(out, n, max, "Most likely too slow"); n = rule(out, n, max, "for the emulation"); }
        else if (v == 504) n = rule(out, n, max, "What the Amiga needs");
        else               { n = rule(out, n, max, "7% over 504; sets the"); n = rule(out, n, max, "core voltage to 1.80 V"); }
        n = rule(out, n, max, "Some video modes run");
        n = rule(out, n, max, "at one clock only");
        n = sub(out, n, max, "Applies", "after a reboot", DESC_PLAIN);
        break;
    case SET_VREG:
        if (v < 1600)       { n = rule(out, n, max, "Cooler, but 504 MHz"); n = rule(out, n, max, "may not hold"); }
        else if (v == 1600)   n = rule(out, n, max, "The tested one at 504");
        else if (v < 1800)  { n = rule(out, n, max, "For a board that hangs"); n = rule(out, n, max, "at 504 MHz; hotter"); }
        else                { n = rule(out, n, max, "What 540 MHz needs;"); n = rule(out, n, max, "hotter"); }
        n = sub(out, n, max, "Applies", "after a reboot", DESC_PLAIN);
        break;
    case SET_SD_HS:
        if (v) {
            n = rule(out, n, max, "Up to 50 MHz on the card,");
            n = rule(out, n, max, "kept only if a CRC test");
            n = rule(out, n, max, "of 128 blocks passes");
        } else {
            n = rule(out, n, max, "25 MHz; try it if a card");
            n = rule(out, n, max, "gives read errors");
        }
        break;
    case SET_FLASH_FREQ:
    case SET_PSRAM_FREQ: {
        // The row is the SCK at the CPU clock set; what is kept is the limit it
        // came from (UiTree.cpp's sckOptions), and another CPU clock divides anew.
        char at[24], lim[20];
        snprintf(at, sizeof at, "At %u MHz CPU", (unsigned)Stage::get(SET_CPU_MHZ));
        n = rule(out, n, max, at);
        snprintf(lim, sizeof lim, "<= %d MHz", (int)v);
        n = sub(out, n, max, "Kept as a limit", lim, DESC_PLAIN);
        n = rule(out, n, max, "Lower it if the board");
        n = rule(out, n, max, "hangs or games crash");
        if (setting == SET_PSRAM_FREQ) n = rule(out, n, max, "(PSRAM: the Amiga RAM)");
        n = sub(out, n, max, "Applies", "after a reboot", DESC_PLAIN);
        break;
    }
    case SET_CURSOR_JOY:
        if (v) {
            n = rule(out, n, max, "Arrows move joystick 2,");
            n = rule(out, n, max, "Left Ctrl is fire; the");
            n = rule(out, n, max, "Amiga no longer gets");
            n = rule(out, n, max, "the arrow keys");
        } else {
            n = rule(out, n, max, "Arrows are keys; use a");
            n = rule(out, n, max, "pad for joystick 2");
        }
        n = rule(out, n, max, "Win+J switches it");
        break;
    case SET_KEY_MOUSE:
        if (v) {
            n = rule(out, n, max, "Keypad 8 2 4 6 (and the");
            n = rule(out, n, max, "diagonals) move the");
            n = rule(out, n, max, "mouse; 0 / 5 left, . /");
            n = rule(out, n, max, "Enter right button");
        } else {
            n = rule(out, n, max, "The keypad is the");
            n = rule(out, n, max, "Amiga's keypad");
        }
        n = rule(out, n, max, "Win+M switches it");
        break;
    case SET_MOUSE_SENS:
        n = rule(out, n, max, "1:1 as the USB mouse");
        n = rule(out, n, max, "reports it. Amiga mice");
        n = rule(out, n, max, "had ~200 dpi: 1/4 for");
        n = rule(out, n, max, "800 dpi (Gobliiins)");
        break;
    case SET_MOUSE_SWAP:
        if (v == 2) { n = rule(out, n, max, "The first button pushed"); n = rule(out, n, max, "alone becomes the left"); }
        else n = rule(out, n, max, v ? "Left and right swapped" : "As the mouse has them");
        break;
    case SET_UI_VGA_SOLID:
        n = rule(out, n, max, v ? "Flat colours, crisp" : "Mixed dots: all colours");
        n = rule(out, n, max, "(the menu on VGA only)");
        break;
    case SET_DBG_UART:
        n = rule(out, n, max, "115200 baud on the");
        n = rule(out, n, max, "board's log pin: boot");
        n = rule(out, n, max, "log, PERF each second");
        n = sub(out, n, max, "Applies", "after a reboot", DESC_PLAIN);
        break;
    }
    return n;
}

int describe(const Node& n, int32_t value, DescLine* out, int max) {
    if (n.setting == SET_KICK) return describeKick(value, out, max);
    if (int c = describeOther(n.setting, value, out, max)) return c;
    if (n.setting == SET_VIDEO_MODE) return describeVideoMode(value, out, max);
    if (n.setting == SET_HPOS) return describePosition(value, out, max);
    if (n.setting == SET_VCENTRE || n.setting == SET_DISK_LED || n.setting == SET_HDMI_CAPTURE || n.setting == SET_CHIP_BUS ||
        n.setting == SET_FRAME_SKIP || n.setting == SET_FAST_RAM)
        return describeOnOff(n.setting, value, out, max);
    if (n.setting == SET_DRIVES) return describeDrives(value, out, max);
    if (n.kind == K_PICK && !strcmp(n.label, "CD drive")) return describeCd(value, out, max);
    if (n.kind == K_PICK && !strcmp(n.label, "Master")) return describeHard(0, value, out, max);
    if (n.kind == K_PICK && !strcmp(n.label, "Slave")) return describeHard(1, value, out, max);
    if (n.kind == K_PICK && n.label[0] == 'D' && n.label[1] == 'F')
        return describeDrive(n.label[2] - '0', value, out, max);
    return 0;
}

}  // namespace nm
