// Input: USB HID keyboards, mice, gamepads and XInput pads, PS/2 keyboards and
// NES/SNES pads, through MURR's frank_input (input_devices.cpp) and pico-speccy's
// funnel: every keyboard becomes HID reports, every report becomes virtual keys
// (MURR's frank/vkeys.h: process_kbd_report / kbdExtraMapping, taken from
// pico-speccy's main.cpp), and every pad pushes
// VK_DPAD_* / VK_MENU_* into the same queue.  input_frame() drains that queue
// into the Amiga once per frame:
//   - keys -> Amiga raw keycodes (amiga_key); PC keys without an Amiga twin:
//     Insert -> Help, Home/End -> keypad ( ), PgUp/PgDn -> right/left Amiga,
//     Win -> left/right Amiga, Menu -> right Amiga
//   - VK_DPAD_* (pads; cursor keys + Left Ctrl while CursorAsJoy) -> joystick in
//     game port 2; cursor keys are not passed on as keys while CursorAsJoy is on
//   - the HID mouse -> port 1 mouse
// Hotkeys (WinUAE's layout): F12 opens the menu (ui/, from pico-speccy), Ctrl+F12
// the DF0 disk browser, Shift+F12 resets the Amiga; Win+J toggles CursorAsJoy
// (pico-speccy's Ctrl+J: Ctrl+J reached the Amiga too), Win+M KeyAsMouse (the
// keypad as the port 1 mouse). F11 resets the Amiga too, Win+F11 reboots the board (asked;
// pico-speccy's F12). Win+F1 is the System info page (pico-speccy's Alt+F1: Alt is
// the Amiga's), Win+F5 the Open file browser (pico-speccy's F5; it opens snapshots
// too: pico-speccy's F2 has no key here), Win+F3 / Win+F4 the snapshot slots
// (pico-speccy's F3 / F4), Alt+Win+F3 / Alt+Win+F4 the current slot at once
// (its Alt+F3 / Alt+F4), Win+F2 warp on / off, Win+F8 the
// performance band (pico-speccy's F8; it runs over the picture, the Amiga runs on). F1..F10 are the Amiga's, Insert its Help key.
#include "input.h"
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "amiga.h"
#include "ui/OSDNewMenu.h"
#include "ui/UiPlatform.h"
#include "ui/ui.h"
#include "input_devices.h"
#include "joymap.h"
#include "app/Config.h"              // CursorAsJoy, joykey, joydef

namespace Mouse {
    bool    seen;
    bool    buttonL, buttonR, buttonM;
    int32_t x, y;
    uint8_t wheel;
}

input_bits_t gamepad1_bits = { false, false, false, false, false, false, false, false };
input_bits_t gamepad2_bits = { false, false, false, false, false, false, false, false };

static volatile bool reset_req, reset_hard;
volatile bool g_ui_text_entry;          // ui/UiDialog.cpp: a line editor owns the keyboard
static bool menu_open;

// Key repeat for the menu (pico-speccy's repeat_handler and the last_key_pressed
// bookkeeping in its kbdPushData): only while the menu is open — the Amiga repeats
// keys itself. F-keys never repeat (one lost key-up would re-open the menu forever).
static vk::VirtualKey last_key_pressed = vk::VirtualKey::VK_NONE;
static uint32_t tickKbdRep;

// The key last pressed (pico-speccy's helper): SortedFiles.h aborts a long sort on F1.
vk::VirtualKey get_last_key_pressed(void) { return last_key_pressed; }

void repeat_handler(void) {
    const vk::VirtualKey v = last_key_pressed;
    if (!menu_open || v == vk::VirtualKey::VK_NONE) return;
    if (v >= vk::VirtualKey::VK_F1 && v <= vk::VirtualKey::VK_F12) return;
    if (tickKbdRep == 0) {
        if (v == vk::VirtualKey::VK_UP) vk::frank_vk_inject(vk::VirtualKey::VK_MENU_UP, true);
        else if (v == vk::VirtualKey::VK_DOWN) vk::frank_vk_inject(vk::VirtualKey::VK_MENU_DOWN, true);
        vk::frank_vk_inject(v, true);
    } else if (time_us_32() - tickKbdRep > 500000) {
        tickKbdRep = 0;
    }
}

void joyPushData(vk::VirtualKey virtualKey, bool down) {
    vk::frank_vk_inject(virtualKey, down);
}

void kbdPushData(vk::VirtualKey virtualKey, bool down) {
    if (down) {
        if (last_key_pressed != virtualKey &&
            last_key_pressed != vk::VirtualKey::VK_MENU_UP &&
            last_key_pressed != vk::VirtualKey::VK_MENU_DOWN) {
            last_key_pressed = virtualKey;
            tickKbdRep = time_us_32();
        }
    } else {
        last_key_pressed = vk::VirtualKey::VK_NONE;
        tickKbdRep = 0;
    }
    vk::frank_vk_inject(virtualKey, down);
}

// ---- HID keyboard reports -> virtual keys (pico-speccy main.cpp) --------------------
// MURR's frank/vkeys.h is the queue: a report's keys become VKs here, the
// menu's own keys ride along (kbdExtraMapping).
inline static bool isInReport(hid_keyboard_report_t const *report, const unsigned char keycode) {
    for (unsigned char i: report->keycode) {
        if (i == keycode) {
            return true;
        }
    }
    return false;
}

// The VK each HID usage is held as (0: not down): MURR's table (frank_vk_from_hid).
static uint8_t pressed_key[256];       // VK_LAST < 256 (vkeys_test checks it)
static inline vk::VirtualKey map_key(uint8_t kc) { return vk::frank_vk_from_hid(kc); }

static void kbdExtraMapping(vk::VirtualKey virtualKey, bool pressed) {
    switch(virtualKey) {
        case vk::VirtualKey::VK_HOME: joyPushData(vk::VirtualKey::VK_MENU_HOME, pressed); break;
        case vk::VirtualKey::VK_UP: {
            joyPushData(vk::VirtualKey::VK_MENU_UP, pressed);
            break;
        }
        case vk::VirtualKey::VK_DOWN: {
            joyPushData(vk::VirtualKey::VK_MENU_DOWN, pressed);
            break;
        }
        case vk::VirtualKey::VK_LEFT: {
            joyPushData(vk::VirtualKey::VK_MENU_LEFT, pressed);
            break;
        }
        case vk::VirtualKey::VK_RIGHT: {
            joyPushData(vk::VirtualKey::VK_MENU_RIGHT, pressed);
            break;
        }
        case vk::VirtualKey::VK_BACKSPACE: joyPushData(vk::VirtualKey::VK_MENU_BS, pressed); break;
        // Space doubles as Enter in menus, but inside a line editor it is a character.
        case vk::VirtualKey::VK_SPACE:     if (!g_ui_text_entry) joyPushData(vk::VirtualKey::VK_MENU_ENTER, pressed); break;
        case vk::VirtualKey::VK_RETURN:    joyPushData(vk::VirtualKey::VK_MENU_ENTER, pressed); break;
        default: break;
    }
    kbdPushData(virtualKey, pressed);
}

typedef struct mod2key_s {
    hid_keyboard_modifier_bm_t mod;
    enum vk::VirtualKey     key;
} mod2key_t;

static mod2key_t mod2key[] = {
    { KEYBOARD_MODIFIER_LEFTALT,    vk::VirtualKey::VK_LALT },
    { KEYBOARD_MODIFIER_RIGHTALT,   vk::VirtualKey::VK_RALT },
    { KEYBOARD_MODIFIER_LEFTCTRL,   vk::VirtualKey::VK_LCTRL},
    { KEYBOARD_MODIFIER_RIGHTCTRL,  vk::VirtualKey::VK_RCTRL},
    { KEYBOARD_MODIFIER_RIGHTSHIFT, vk::VirtualKey::VK_RSHIFT},
    { KEYBOARD_MODIFIER_LEFTSHIFT,  vk::VirtualKey::VK_LSHIFT},
    { KEYBOARD_MODIFIER_RIGHTGUI,   vk::VirtualKey::VK_RGUI},
    { KEYBOARD_MODIFIER_LEFTGUI,    vk::VirtualKey::VK_LGUI},
};

// The one funnel for the USB and PS/2 keyboards (input_devices.cpp), and
// for the SDL keyboard on the PC (host/sdl).
void process_kbd_report(
    hid_keyboard_report_t const *report,
    hid_keyboard_report_t const *prev_report
) {
    for (size_t i = 0; i < sizeof(mod2key) / sizeof(mod2key[0]); ++i) {
        if (report->modifier & mod2key[i].mod) {
            if (!pressed_key[mod2key[i].key]) {
                pressed_key[mod2key[i].key] = mod2key[i].key;
                kbdExtraMapping(mod2key[i].key, true);
            }
        } else {
            if (pressed_key[mod2key[i].key]) {
                kbdExtraMapping(mod2key[i].key, false);
                pressed_key[mod2key[i].key] = 0;
            }
        }
    }
    for (uint8_t pkc: prev_report->keycode) {
        if (!pkc) continue;
        bool key_still_pressed = false;
        for (uint8_t kc: report->keycode) {
            if (kc == pkc) {
                key_still_pressed = true;
                break;
            }
        }
        if (!key_still_pressed) {
            kbdExtraMapping((vk::VirtualKey)pressed_key[pkc], false);
            pressed_key[pkc] = 0;
        }
    }
    for (uint8_t kc: report->keycode) {
        if (!kc) continue;
        uint8_t* pk = pressed_key + kc;
        vk::VirtualKey vk = (vk::VirtualKey)*pk;
        if (vk == vk::VirtualKey::VK_NONE) { // it was not yet pressed
            vk = map_key(kc);
            if (vk != vk::VirtualKey::VK_NONE) {
                *pk = (uint8_t)vk;
                kbdExtraMapping(vk, true);
            }
        }
    }
}

// ---- virtual keys -> Amiga ----------------------------------------------------------
#define AK_NONE 0xFF
static uint8_t vk_to_amiga(vk::VirtualKey vk) {
    using namespace vk;
    if (vk >= VK_A && vk <= VK_Z) {
        static const uint8_t letters[26] = {
            0x20, 0x35, 0x33, 0x22, 0x12, 0x23, 0x24, 0x25, 0x17, 0x26, 0x27, 0x28, 0x37,   // A-M
            0x36, 0x18, 0x19, 0x10, 0x13, 0x21, 0x14, 0x16, 0x34, 0x11, 0x32, 0x15, 0x31 }; // N-Z
        return letters[vk - VK_A];
    }
    if (vk >= VK_1 && vk <= VK_9) return (uint8_t)(0x01 + (vk - VK_1));
    if (vk >= VK_F1 && vk <= VK_F10) return (uint8_t)(0x50 + (vk - VK_F1));
    switch (vk) {
    case VK_0:            return 0x0A;
    case VK_SPACE:        return 0x40;
    case VK_TILDE:        return 0x00;   // ` key
    case VK_MINUS:        return 0x0B;
    case VK_EQUALS:       return 0x0C;
    case VK_BACKSLASH:    return 0x0D;
    case VK_LEFTBRACKET:  return 0x1A;
    case VK_RIGHTBRACKET: return 0x1B;
    case VK_SEMICOLON:    return 0x29;
    case VK_QUOTE:        return 0x2A;
    case VK_COMMA:        return 0x38;
    case VK_PERIOD:       return 0x39;
    case VK_SLASH:        return 0x3A;
    case VK_LESS:         return 0x30;   // intl <> left of Z
    case VK_RETURN:       return 0x44;
    case VK_ESCAPE:       return 0x45;
    case VK_BACKSPACE:    return 0x41;
    case VK_TAB:          return 0x42;
    case VK_DELETE:       return 0x46;
    case VK_CAPSLOCK:     return 0x62;
    case VK_UP:           return 0x4C;
    case VK_DOWN:         return 0x4D;
    case VK_RIGHT:        return 0x4E;
    case VK_LEFT:         return 0x4F;
    case VK_INSERT:       return 0x5F;   // Help
    case VK_HOME:         return 0x5A;   // keypad (
    case VK_END:          return 0x5B;   // keypad )
    case VK_PAGEUP:       return 0x67;   // right Amiga
    case VK_PAGEDOWN:     return 0x66;   // left Amiga
    case VK_APPLICATION:  return 0x67;   // right Amiga
    case VK_LSHIFT:       return 0x60;
    case VK_RSHIFT:       return 0x61;
    case VK_LCTRL:        return 0x63;
    case VK_RCTRL:        return 0x63;
    case VK_LALT:         return 0x64;
    case VK_RALT:         return 0x65;
    case VK_LGUI:         return 0x66;
    case VK_RGUI:         return 0x67;
    case VK_KP_0:         return 0x0F;
    case VK_KP_1:         return 0x1D;
    case VK_KP_2:         return 0x1E;
    case VK_KP_3:         return 0x1F;
    case VK_KP_4:         return 0x2D;
    case VK_KP_5:         return 0x2E;
    case VK_KP_6:         return 0x2F;
    case VK_KP_7:         return 0x3D;
    case VK_KP_8:         return 0x3E;
    case VK_KP_9:         return 0x3F;
    case VK_KP_PERIOD:    return 0x3C;
    case VK_KP_ENTER:     return 0x43;
    case VK_KP_MINUS:     return 0x4A;
    case VK_KP_PLUS:      return 0x5E;
    case VK_KP_DIVIDE:    return 0x5C;
    case VK_KP_MULTIPLY:  return 0x5D;
    case VK_NUMLOCK:      return 0x5A;   // keypad ( (PC num lock sits there)
    default:              return AK_NONE;
    }
}

// Amiga keys currently down, so the menu can release them on the way in.
static uint8_t amiga_down[(0x68 + 7) / 8];

static void send_amiga_key(uint8_t code, bool down) {
    const uint8_t bit = (uint8_t)(1u << (code & 7));
    if (down) amiga_down[code >> 3] |= bit; else amiga_down[code >> 3] &= (uint8_t)~bit;
    amiga_key(code, down);
}

static void release_amiga_keys(void) {
    for (uint8_t c = 0; c < 0x68; c++)
        if (amiga_down[c >> 3] & (1u << (c & 7))) send_amiga_key(c, false);
}

// ---- the pad's map (joymap.h) ---------------------------------------------------------
// The pad's controls arrive as VK_DPAD_* (directions, A, B, Start, Select: the
// drivers' joyPushData) and VK_JOY_* (the rest: their kbdPushData); the keyboard's
// keys as themselves.  Each frame the held ones are turned into actions through
// Config::joydef / Config::joykey (the keys only with Keyboard as joystick on).
const char *const joymap_action_name[JOY_ACTIONS] = {
    "None", "Up", "Down", "Left", "Right", "Red", "Blue", "Green", "Yellow", "Play", "Reverse", "Forward" };
const char *const joymap_slot_name[JOY_SLOTS] = {
    "Left", "Right", "Up", "Down", "Start", "Select", "A", "B", "C", "X", "Y", "Z", "L2", "R2" };
static const vk::VirtualKey kSlotVk[JOY_SLOTS] = {
    vk::VirtualKey::VK_DPAD_LEFT, vk::VirtualKey::VK_DPAD_RIGHT, vk::VirtualKey::VK_DPAD_UP,
    vk::VirtualKey::VK_DPAD_DOWN, vk::VirtualKey::VK_DPAD_START, vk::VirtualKey::VK_DPAD_SELECT,
    vk::VirtualKey::VK_DPAD_FIRE, vk::VirtualKey::VK_DPAD_ALTFIRE, vk::VirtualKey::VK_JOY_C,
    vk::VirtualKey::VK_JOY_X, vk::VirtualKey::VK_JOY_Y, vk::VirtualKey::VK_JOY_Z,
    vk::VirtualKey::VK_JOY_L2, vk::VirtualKey::VK_JOY_R2 };

// A is red (fire), B blue, X green, Y yellow - the CD32 pad's diamond on a SNES /
// XInput one; the shoulders and the triggers reverse and forward; Start play.
void joymap_pad_defaults(uint8_t out[JOY_SLOTS]) {
    static const uint8_t k[JOY_SLOTS] = { JOY_A_LEFT, JOY_A_RIGHT, JOY_A_UP, JOY_A_DOWN, JOY_A_PLAY, JOY_A_NONE,
        JOY_A_RED, JOY_A_BLUE, JOY_A_FFW, JOY_A_GREEN, JOY_A_YELLOW, JOY_A_RWD, JOY_A_RWD, JOY_A_FFW };
    memcpy(out, k, sizeof k);
}
void joymap_key_defaults(uint16_t out[JOY_ACTIONS]) {
    memset(out, 0, JOY_ACTIONS * sizeof out[0]);
    out[JOY_A_UP] = vk::VK_UP; out[JOY_A_DOWN] = vk::VK_DOWN;
    out[JOY_A_LEFT] = vk::VK_LEFT; out[JOY_A_RIGHT] = vk::VK_RIGHT;
    out[JOY_A_RED] = vk::VK_LCTRL; out[JOY_A_BLUE] = vk::VK_RCTRL;
}
bool joymap_slot_down(int slot) { return slot >= 0 && slot < JOY_SLOTS && vk::frank_vk_down(kSlotVk[slot]); }
static bool is_lower(uint16_t vk) { return vk >= vk::VK_a && vk <= vk::VK_z; }
bool joymap_key_down(uint16_t vk) {
    if (!vk) return false;
    if (vk::frank_vk_down((vk::VirtualKey)vk)) return true;
    return is_lower(vk) && vk::frank_vk_down((vk::VirtualKey)(vk - vk::VK_a + vk::VK_A));
}
uint16_t joymap_key_norm(uint16_t vk) {
    if (vk == vk::VK_NONE || vk >= vk::VK_JOY_RIGHT) return 0;       // the pad's and the menu's own
    if (vk >= vk::VK_A && vk <= vk::VK_Z) return (uint16_t)(vk - vk::VK_A + vk::VK_a);
    return vk;
}
const char *joymap_key_name(uint16_t vk, char out[16]) {
    static const struct { uint16_t vk; const char *n; } k[] = {
        { vk::VK_SPACE, "Space" }, { vk::VK_UP, "Up" }, { vk::VK_DOWN, "Down" }, { vk::VK_LEFT, "Left" },
        { vk::VK_RIGHT, "Right" }, { vk::VK_LCTRL, "Left Ctrl" }, { vk::VK_RCTRL, "Right Ctrl" },
        { vk::VK_LSHIFT, "Left Shift" }, { vk::VK_RSHIFT, "Right Shift" }, { vk::VK_LALT, "Left Alt" },
        { vk::VK_RALT, "Right Alt" }, { vk::VK_RETURN, "Enter" }, { vk::VK_TAB, "Tab" },
        { vk::VK_BACKSPACE, "Backspace" }, { vk::VK_INSERT, "Insert" }, { vk::VK_DELETE, "Delete" },
        { vk::VK_HOME, "Home" }, { vk::VK_END, "End" }, { vk::VK_PAGEUP, "PgUp" }, { vk::VK_PAGEDOWN, "PgDn" },
        { vk::VK_CAPSLOCK, "Caps Lock" }, { vk::VK_KP_ENTER, "KP Enter" }, { vk::VK_KP_PLUS, "KP +" },
        { vk::VK_KP_MINUS, "KP -" }, { vk::VK_KP_MULTIPLY, "KP *" }, { vk::VK_KP_DIVIDE, "KP /" },
        { vk::VK_KP_PERIOD, "KP ." }, { vk::VK_COMMA, "," }, { vk::VK_PERIOD, "." }, { vk::VK_SLASH, "/" },
        { vk::VK_SEMICOLON, ";" }, { vk::VK_QUOTE, "'" }, { vk::VK_LEFTBRACKET, "[" },
        { vk::VK_RIGHTBRACKET, "]" }, { vk::VK_BACKSLASH, "\\" }, { vk::VK_MINUS, "-" }, { vk::VK_EQUALS, "=" },
        { vk::VK_GRAVEACCENT, "`" },
    };
    if (!vk) snprintf(out, 16, "None");
    else if (is_lower(vk)) snprintf(out, 16, "%c", 'A' + (vk - vk::VK_a));
    else if (vk >= vk::VK_A && vk <= vk::VK_Z) snprintf(out, 16, "%c", 'A' + (vk - vk::VK_A));
    else if (vk >= vk::VK_0 && vk <= vk::VK_9) snprintf(out, 16, "%c", '0' + (vk - vk::VK_0));
    else if (vk >= vk::VK_KP_0 && vk <= vk::VK_KP_9) snprintf(out, 16, "KP %c", '0' + (vk - vk::VK_KP_0));
    else if (vk >= vk::VK_F1 && vk <= vk::VK_F12) snprintf(out, 16, "F%d", 1 + (vk - vk::VK_F1));
    else {
        const char *n = NULL;
        for (const auto &e : k) if (e.vk == vk) n = e.n;
        if (n) snprintf(out, 16, "%s", n); else snprintf(out, 16, "Key %u", (unsigned)vk);
    }
    return out;
}

// Keyboard as mouse (Config::KeyAsMouse, Win+M): the keypad drives the port 1
// mouse - 8 2 4 6 and the diagonals 7 9 1 3 move it, faster the longer they are
// held; 0 and 5 are the left button, . and Enter the right one.  Without NumLock
// a PS/2 keypad sends its second meaning (KP_UP for 8, ...): both are taken.
// Such keys do not reach the Amiga while it is on.
using vk::VirtualKey;
static bool kp_down(VirtualKey a, VirtualKey b) { return vk::frank_vk_down(a) || vk::frank_vk_down(b); }
static bool mouse_key(VirtualKey vk) {
    switch (vk) {
    case VirtualKey::VK_KP_0: case VirtualKey::VK_KP_1: case VirtualKey::VK_KP_2: case VirtualKey::VK_KP_3:
    case VirtualKey::VK_KP_4: case VirtualKey::VK_KP_5: case VirtualKey::VK_KP_6: case VirtualKey::VK_KP_7:
    case VirtualKey::VK_KP_8: case VirtualKey::VK_KP_9: case VirtualKey::VK_KP_PERIOD: case VirtualKey::VK_KP_ENTER:
    case VirtualKey::VK_KP_INSERT: case VirtualKey::VK_KP_END: case VirtualKey::VK_KP_DOWN: case VirtualKey::VK_KP_PAGEDOWN:
    case VirtualKey::VK_KP_LEFT: case VirtualKey::VK_KP_CENTER: case VirtualKey::VK_KP_RIGHT: case VirtualKey::VK_KP_HOME:
    case VirtualKey::VK_KP_UP: case VirtualKey::VK_KP_PAGEUP: case VirtualKey::VK_KP_DELETE:
        return true;
    default:
        return false;
    }
}
// The keypad's move this frame and its buttons (KeyAsMouse).
static void keypad_mouse(int *dx, int *dy, bool *lmb, bool *rmb) {
    static uint8_t held;                         // frames a direction has been held
    *dx = *dy = 0;
    *lmb = *rmb = false;
    if (!Config::KeyAsMouse) { held = 0; return; }
    const bool k7 = kp_down(VirtualKey::VK_KP_7, VirtualKey::VK_KP_HOME), k8 = kp_down(VirtualKey::VK_KP_8, VirtualKey::VK_KP_UP);
    const bool k9 = kp_down(VirtualKey::VK_KP_9, VirtualKey::VK_KP_PAGEUP), k4 = kp_down(VirtualKey::VK_KP_4, VirtualKey::VK_KP_LEFT);
    const bool k6 = kp_down(VirtualKey::VK_KP_6, VirtualKey::VK_KP_RIGHT), k1 = kp_down(VirtualKey::VK_KP_1, VirtualKey::VK_KP_END);
    const bool k2 = kp_down(VirtualKey::VK_KP_2, VirtualKey::VK_KP_DOWN), k3 = kp_down(VirtualKey::VK_KP_3, VirtualKey::VK_KP_PAGEDOWN);
    const int x = (k6 || k9 || k3) - (k4 || k7 || k1), y = (k2 || k1 || k3) - (k8 || k7 || k9);
    if (x || y) {
        // 1 count a frame at first (a lowres pixel: fine placing), 12 after ~1 s.
        const int speed = held < 8 ? 1 : held < 50 ? 1 + (held - 8) / 4 : 12;
        if (held < 255) held++;
        *dx = x * speed;
        *dy = y * speed;
    } else {
        held = 0;
    }
    *lmb = kp_down(VirtualKey::VK_KP_0, VirtualKey::VK_KP_INSERT) || kp_down(VirtualKey::VK_KP_5, VirtualKey::VK_KP_CENTER);
    *rmb = kp_down(VirtualKey::VK_KP_PERIOD, VirtualKey::VK_KP_DELETE) || vk::frank_vk_down(VirtualKey::VK_KP_ENTER);
}

// A key the map uses while the keyboard is the joystick: the Amiga does not get it.
static bool joy_key(vk::VirtualKey vk) {
    const uint16_t n = joymap_key_norm((uint16_t)vk);
    if (!n) return false;
    for (int a = 1; a < JOY_ACTIONS; a++) if (Config::joykey[a] == n) return true;
    return false;
}

void input_frame(void) {
    vk::VirtualKeyItem item;
    while (vk::frank_vk_available() && vk::frank_vk_next(&item)) {
        // F12 is the emulator's key (as on WinUAE): the menu; with Ctrl the disk
        // browser for DF0, with Shift a reset. F1..F10 belong to the Amiga.
        if (item.vk == vk::VirtualKey::VK_F12) {
            if (!item.down) continue;
            const bool ctrl  = vk::frank_vk_down(vk::VirtualKey::VK_LCTRL) || vk::frank_vk_down(vk::VirtualKey::VK_RCTRL);
            const bool shift = vk::frank_vk_down(vk::VirtualKey::VK_LSHIFT) || vk::frank_vk_down(vk::VirtualKey::VK_RSHIFT);
            if (shift) { reset_req = true; continue; }
            // The Amiga must not see keys held across the menu (the Ctrl of
            // Ctrl+F12 included): release what it thinks is down, then hand
            // the screen over.
            release_amiga_keys();
            menu_open = true;
            if (ctrl) nm::runDiskInsert(0);
            else      nm::run();
            menu_open = false;
            vk::frank_vk_flush();
            continue;
        }
        // F11: reset the Amiga (as Shift+F12); Win+F11: reboot the board, asked.
        if (item.vk == vk::VirtualKey::VK_F11) {
            if (!item.down) continue;
            if (vk::frank_vk_down(vk::VirtualKey::VK_LGUI) || vk::frank_vk_down(vk::VirtualKey::VK_RGUI)) {
                release_amiga_keys();
                menu_open = true;
                nm::runRebootAsk();
                menu_open = false;
                vk::frank_vk_flush();
            } else {
                reset_req = true;
            }
            continue;
        }
        // Win+J: keyboard as joystick, Win+M: keyboard (keypad) as mouse; the
        // letter does not reach the Amiga (Win does: its left Amiga key).
        if ((item.vk == vk::VirtualKey::VK_J || item.vk == vk::VirtualKey::VK_M) &&
            (vk::frank_vk_down(vk::VirtualKey::VK_LGUI) || vk::frank_vk_down(vk::VirtualKey::VK_RGUI))) {
            if (item.down) {
                if (item.vk == vk::VirtualKey::VK_J) {
                    Config::CursorAsJoy = !Config::CursorAsJoy;
                    ui_osd_label(Config::CursorAsJoy ? "Keyboard joystick on" : "Keyboard joystick off");
                } else {
                    Config::KeyAsMouse = !Config::KeyAsMouse;
                    ui_osd_label(Config::KeyAsMouse ? "Keyboard mouse on" : "Keyboard mouse off");
                }
            }
            continue;
        }
        // Win+F2: warp on / off (Options > Warp; main.c).
        if (item.vk == vk::VirtualKey::VK_F2 && item.down &&
            (vk::frank_vk_down(vk::VirtualKey::VK_LGUI) || vk::frank_vk_down(vk::VirtualKey::VK_RGUI))) {
            settings_toggle_warp();
            ui_osd_label(Config::warp ? "Warp on" : "Warp off");
            continue;
        }
        // Win+F8: the performance band, over the running Amiga.
        if (item.vk == vk::VirtualKey::VK_F8 && item.down &&
            (vk::frank_vk_down(vk::VirtualKey::VK_LGUI) || vk::frank_vk_down(vk::VirtualKey::VK_RGUI))) {
            ui_stats_toggle();
            continue;
        }
        // Win+F1: the System info page; Win+F5: Open file (the Amiga saw Win as
        // an Amiga key: released).
        if ((item.vk == vk::VirtualKey::VK_F1 || item.vk == vk::VirtualKey::VK_F5) && item.down &&
            (vk::frank_vk_down(vk::VirtualKey::VK_LGUI) || vk::frank_vk_down(vk::VirtualKey::VK_RGUI))) {
            release_amiga_keys();
            menu_open = true;
            if (item.vk == vk::VirtualKey::VK_F1) nm::runSysInfo();
            else                                     nm::runOpenFile();
            menu_open = false;
            vk::frank_vk_flush();
            continue;
        }
        // Win+F3 / Win+F4: Snapshots > Quick slots, Enter loading / saving; with
        // Alt, the current slot at once.
        if ((item.vk == vk::VirtualKey::VK_F3 || item.vk == vk::VirtualKey::VK_F4) && item.down &&
            (vk::frank_vk_down(vk::VirtualKey::VK_LGUI) || vk::frank_vk_down(vk::VirtualKey::VK_RGUI))) {
            const bool alt = vk::frank_vk_down(vk::VirtualKey::VK_LALT) || vk::frank_vk_down(vk::VirtualKey::VK_RALT);
            const bool save = item.vk == vk::VirtualKey::VK_F4;
            release_amiga_keys();
            menu_open = true;
            if (alt) nm::runQuickSnap(save);
            else     nm::runPersist(save);
            menu_open = false;
            vk::frank_vk_flush();
            continue;
        }
        if (Config::CursorAsJoy && joy_key(item.vk)) continue;
        if (Config::KeyAsMouse && mouse_key(item.vk)) continue;
        uint8_t code = vk_to_amiga(item.vk);
        if (code != AK_NONE) send_amiga_key(code, item.down);
    }

    // Game port 2: the pad's controls through its map, and the keyboard's keys.
    uint32_t act = 0;
    for (int i = 0; i < JOY_SLOTS; i++)
        if (vk::frank_vk_down(kSlotVk[i])) act |= 1u << Config::joydef[i];
    if (Config::CursorAsJoy)
        for (int a = 1; a < JOY_ACTIONS; a++)
            if (joymap_key_down(Config::joykey[a])) act |= 1u << a;
    const auto on = [act](int a) { return (act >> a) & 1u; };
    amiga_joystick(1, (uint8_t)(on(JOY_A_UP) | on(JOY_A_DOWN) << 1 | on(JOY_A_LEFT) << 2 | on(JOY_A_RIGHT) << 3),
                   on(JOY_A_RED));
    // The other buttons: the CD32 pad's; blue is the second fire button anywhere.
    amiga_cd32_pad((uint8_t)((on(JOY_A_RED) ? AMIGA_PAD_RED : 0) | (on(JOY_A_BLUE) ? AMIGA_PAD_BLUE : 0) |
                             (on(JOY_A_GREEN) ? AMIGA_PAD_GREEN : 0) | (on(JOY_A_YELLOW) ? AMIGA_PAD_YELLOW : 0) |
                             (on(JOY_A_PLAY) ? AMIGA_PAD_PLAY : 0) | (on(JOY_A_RWD) ? AMIGA_PAD_RWD : 0) |
                             (on(JOY_A_FFW) ? AMIGA_PAD_FFW : 0)));

    // Port 1 mouse: input_devices.cpp accumulates Mouse::x / y (y up-positive).
    static int32_t last_x, last_y;
    const int32_t x = Mouse::x, y = Mouse::y;
    int kx, ky;
    bool kl, kr;
    keypad_mouse(&kx, &ky, &kl, &kr);
    amiga_mouse(x - last_x + kx, last_y - y + ky, Mouse::buttonL || kl, Mouse::buttonR || kr);
    last_x = x; last_y = y;
}

// ---- API ---------------------------------------------------------------------------

void input_init(void) {
    vk::frank_vk_set_poll(repeat_me_for_input);   // the menu's waits on the queue keep the devices polled
    input_devices_init();
    if (!Config::loaded) {                       // no card: the maps' defaults
        joymap_pad_defaults(Config::joydef);
        joymap_key_defaults(Config::joykey);
    }
}

void input_poll(void) { repeat_me_for_input(); }

void input_request_reset(void) { reset_hard = true; reset_req = true; }

// ---- the menu's keyboard (ui/UiPlatform.h) ---------------------------------------
namespace nm {
bool uiKeyAvailable() { return vk::frank_vk_available() != 0; }
// A pad's B (VK_MENU_BACK) is Esc to every screen: a level up, a dialog cancelled.
// The emulation never sees it (input_frame drops the menu's own keys).
bool uiReadKey(vk::VirtualKeyItem* k) {
    if (!vk::frank_vk_next(k)) return false;
    if (k->vk == vk::VirtualKey::VK_MENU_BACK) k->vk = vk::VirtualKey::VK_ESCAPE;
    return true;
}
}

int input_reset_requested(void) {
    const int r = reset_req ? reset_hard ? 2 : 1 : 0;
    reset_req = reset_hard = false;
    return r;
}

bool input_keyboard_mounted(void) { return input_devices_keyboard_mounted(); }
