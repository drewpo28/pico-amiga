// The board's input devices behind input.cpp, from MURR (frank/input.h): USB
// keyboards, mice and pads (HID and XInput, through a hub), the PS/2 keyboard and
// the NES/SNES pads.  Its events are turned into what pico-speccy's drivers used to
// hand input.cpp: HID keyboard reports, the pads' virtual keys, the Mouse counters.
// On the PC, host/sdl provides the same functions over SDL.
#include "input_devices.h"
#include "app/Config.h"              // secondJoy, mouse_sens, mouse_swap
#include "pico/stdlib.h"
#include "audio_out.h"
#include "dbg_uart.h"
#include "frank/input.h"
#include <stdio.h>
#include <string.h>

using vk::VirtualKey;

// ---- keyboards: MURR's key events -> one HID boot report -------------------------
// USB (FRANK_USB_KBD_EXACT_MODS: each modifier its own usage, E0..E7) and PS/2
// give the same events; the report is rebuilt from them and diffed by input.cpp's
// process_kbd_report(), as the keyboards' own reports were.
static hid_keyboard_report_t kbd_now, kbd_prev;

static void kbd_event(const frank_key_t &ev) {
    if (ev.key >= 0xE0 && ev.key <= 0xE7) {
        const uint8_t m = (uint8_t)(1u << (ev.key - 0xE0));
        kbd_now.modifier = ev.down ? (kbd_now.modifier | m) : (kbd_now.modifier & ~m);
    } else if (ev.down) {
        int free_slot = -1;
        for (int i = 0; i < 6; i++) {
            if (kbd_now.keycode[i] == ev.key) return;
            if (!kbd_now.keycode[i] && free_slot < 0) free_slot = i;
        }
        if (free_slot < 0) return;              // a seventh key: as a boot keyboard, dropped
        kbd_now.keycode[free_slot] = ev.key;
    } else {
        for (int i = 0; i < 6; i++)
            if (kbd_now.keycode[i] == ev.key) kbd_now.keycode[i] = 0;
    }
    process_kbd_report(&kbd_now, &kbd_prev);
    kbd_prev = kbd_now;
}

// ---- pads -> the menu's and the joystick's virtual keys ---------------------------
// As pico-speccy's drivers mapped every pad: the direction and the two fire buttons
// drive the menu (A selects, B goes back) and (unless Devices > Second joystick takes
// the pad) the joystick; the other four face/shoulder buttons and the triggers are
// the CD32 pad's extra keys.
struct PadMap { uint32_t bit; VirtualKey menu, dpad; bool kbd; };

static void pad_apply(uint32_t now, uint32_t &prev, const PadMap *map, int n) {
    const uint32_t changed = now ^ prev;
    prev = now;
    if (!changed) return;
    for (int i = 0; i < n; i++) {
        const PadMap &m = map[i];
        if (!(changed & m.bit)) continue;
        const bool down = (now & m.bit) != 0;
        if (m.kbd) { kbdPushData(m.dpad, down); continue; }
        if (m.menu != VirtualKey::VK_NONE) joyPushData(m.menu, down);
        if (Config::secondJoy != 1) joyPushData(m.dpad, down);
    }
}

// USB pads: south (A / cross) fires and selects, east (B / circle) is the second
// button and the menu's Back.
static const PadMap kUsbMap[] = {
    { FRANK_PAD_UP,     VirtualKey::VK_MENU_UP,    VirtualKey::VK_DPAD_UP,      false },
    { FRANK_PAD_DOWN,   VirtualKey::VK_MENU_DOWN,  VirtualKey::VK_DPAD_DOWN,    false },
    { FRANK_PAD_LEFT,   VirtualKey::VK_MENU_LEFT,  VirtualKey::VK_DPAD_LEFT,    false },
    { FRANK_PAD_RIGHT,  VirtualKey::VK_MENU_RIGHT, VirtualKey::VK_DPAD_RIGHT,   false },
    { FRANK_PAD_SOUTH,  VirtualKey::VK_MENU_ENTER, VirtualKey::VK_DPAD_FIRE,    false },
    { FRANK_PAD_EAST,   VirtualKey::VK_MENU_BACK,  VirtualKey::VK_DPAD_ALTFIRE, false },
    { FRANK_PAD_START,  VirtualKey::VK_MENU_HOME,  VirtualKey::VK_DPAD_START,   false },
    { FRANK_PAD_SELECT, VirtualKey::VK_MENU_BS,    VirtualKey::VK_DPAD_SELECT,  false },
    { FRANK_PAD_WEST,   VirtualKey::VK_NONE,       VirtualKey::VK_JOY_X,        true  },
    { FRANK_PAD_NORTH,  VirtualKey::VK_NONE,       VirtualKey::VK_JOY_Y,        true  },
    { FRANK_PAD_L1,     VirtualKey::VK_NONE,       VirtualKey::VK_JOY_Z,        true  },
    { FRANK_PAD_R1,     VirtualKey::VK_NONE,       VirtualKey::VK_JOY_C,        true  },
    { FRANK_PAD_L2,     VirtualKey::VK_NONE,       VirtualKey::VK_JOY_L2,       true  },
    { FRANK_PAD_R2,     VirtualKey::VK_NONE,       VirtualKey::VK_JOY_R2,       true  },
};

// NES / SNES pad 1 (frank_input_pad_nes: B = south, A = east, Y = west, X = north):
// A fires and selects, B is the second button and the menu's Back; SNES X / Y / L / R
// the extra keys.
static const PadMap kNesMap[] = {
    { FRANK_PAD_UP,     VirtualKey::VK_MENU_UP,    VirtualKey::VK_DPAD_UP,      false },
    { FRANK_PAD_DOWN,   VirtualKey::VK_MENU_DOWN,  VirtualKey::VK_DPAD_DOWN,    false },
    { FRANK_PAD_LEFT,   VirtualKey::VK_MENU_LEFT,  VirtualKey::VK_DPAD_LEFT,    false },
    { FRANK_PAD_RIGHT,  VirtualKey::VK_MENU_RIGHT, VirtualKey::VK_DPAD_RIGHT,   false },
    { FRANK_PAD_EAST,   VirtualKey::VK_MENU_ENTER, VirtualKey::VK_DPAD_FIRE,    false },
    { FRANK_PAD_SOUTH,  VirtualKey::VK_MENU_BACK,  VirtualKey::VK_DPAD_ALTFIRE, false },
    { FRANK_PAD_START,  VirtualKey::VK_MENU_HOME,  VirtualKey::VK_DPAD_START,   false },
    { FRANK_PAD_SELECT, VirtualKey::VK_MENU_BS,    VirtualKey::VK_DPAD_SELECT,  false },
    { FRANK_PAD_NORTH,  VirtualKey::VK_NONE,       VirtualKey::VK_JOY_X,        false },
    { FRANK_PAD_WEST,   VirtualKey::VK_NONE,       VirtualKey::VK_JOY_Y,        false },
    { FRANK_PAD_L1,     VirtualKey::VK_NONE,       VirtualKey::VK_JOY_Z,        false },
    { FRANK_PAD_R1,     VirtualKey::VK_NONE,       VirtualKey::VK_JOY_C,        false },
};

static uint32_t usb_pad_prev, nes_pad_prev;

static void pads_poll(void) {
    pad_apply(frank_input_pad_usb(), usb_pad_prev, kUsbMap, sizeof kUsbMap / sizeof kUsbMap[0]);
    pad_apply(frank_input_pad_nes(0), nes_pad_prev, kNesMap, sizeof kNesMap / sizeof kNesMap[0]);
    const uint32_t p2 = frank_input_pad_nes(1);
    gamepad2_bits.a      = (p2 & FRANK_PAD_EAST) != 0;
    gamepad2_bits.b      = (p2 & FRANK_PAD_SOUTH) != 0;
    gamepad2_bits.select = (p2 & FRANK_PAD_SELECT) != 0;
    gamepad2_bits.start  = (p2 & FRANK_PAD_START) != 0;
    gamepad2_bits.up     = (p2 & FRANK_PAD_UP) != 0;
    gamepad2_bits.down   = (p2 & FRANK_PAD_DOWN) != 0;
    gamepad2_bits.left   = (p2 & FRANK_PAD_LEFT) != 0;
    gamepad2_bits.right  = (p2 & FRANK_PAD_RIGHT) != 0;
}

// ---- mice -> the Mouse counters input.cpp reads -----------------------------------
// Sensitivity: Config::mouse_sens is a Q8 multiplier on the raw counts, the leftover
// fraction kept (a plain shift dropped small moves, and asymmetrically: a slow hand
// crept left and up). Swap buttons = Auto: the first button pressed alone becomes
// left, for the power-on session.
static int32_t mouse_frac_x, mouse_frac_y;
static int8_t  s_auto_swap = -1;

static void mouse_poll(void) {
    int dx, dy, wheel;
    uint8_t b;
    if (!frank_input_mouse(&dx, &dy, &wheel, &b)) return;
    dy = -dy;                                   // MURR's is up-positive; HID counts are down
    bool bl = b & 1, br = (b & 2) != 0;
    Mouse::seen = true;
    if (Config::mouse_swap == 2 && s_auto_swap < 0 && bl != br) {
        s_auto_swap = bl ? 0 : 1;
        printf("mouse: Swap buttons auto: the %s button is left\n", bl ? "left" : "right");
    }
    if (Config::mouse_swap == 1 || (Config::mouse_swap == 2 && s_auto_swap == 1)) { const bool t = bl; bl = br; br = t; }
    Mouse::buttonL = bl;
    Mouse::buttonR = br;
    Mouse::buttonM = (b & 4) != 0;
    const int32_t sens = (int32_t)Config::mouse_sens;
    mouse_frac_x += dx * sens;
    mouse_frac_y += dy * sens;
    const int32_t step_x = mouse_frac_x >> 8, step_y = mouse_frac_y >> 8;
    mouse_frac_x -= step_x << 8;
    mouse_frac_y -= step_y << 8;
    Mouse::x += step_x;
    Mouse::y -= step_y;
    Mouse::wheel += (uint8_t)wheel;
}

// Called often from the main loop and from Keyboard::virtualKeyAvailable().
void repeat_me_for_input() {
    static uint32_t last_rep = time_us_32();
    frank_input_poll();
    frank_key_t ev;
    while (frank_input_key(&ev)) kbd_event(ev);
    pads_poll();
    mouse_poll();
    const uint32_t now = time_us_32();
    if (now - last_rep > 150000) {              // the menu's key repeat
        repeat_handler();
        last_rep = now;
    }
}

void input_devices_init(void) {
#if defined(DBG_UART_KBD_CLOCK_PIN)
    // The UART log's TX is the PS/2 clock pin: the keyboard moves to the free
    // pair (pico-speccy's), and the NES pad yields if that pair is its own.
    const bool kbd_moved = dbg_uart_active();
    frank_input_set_ps2_kbd_pin(kbd_moved ? DBG_UART_KBD_CLOCK_PIN : KBD_CLOCK_PIN);
#elif defined(KBD_ALT_CLOCK_PIN)
    // ZERO2: the PCM5122 board's control I2C sits on the PS/2 pins; with the
    // board fitted the keyboard is wired to the alternate pair.
    frank_input_set_ps2_kbd_pin(audio_out_pcm5122_present() ? KBD_ALT_CLOCK_PIN : KBD_CLOCK_PIN);
#else
    frank_input_set_ps2_kbd_pin(KBD_CLOCK_PIN);
#endif
#ifdef USE_NESPAD
    // Our wiring (pico-speccy's), two pads, the second's data on data + 1.
    frank_input_set_nespad_pins(NES_GPIO_CLK, NES_GPIO_DATA, NES_GPIO_LAT, 2);
#if defined(DBG_UART_KBD_CLOCK_PIN) && defined(DBG_UART_NES_OFF)
    frank_input_set_nespad(!kbd_moved);
#endif
#else
    frank_input_set_nespad(false);
#endif
    frank_input_init();
}

bool input_devices_keyboard_mounted(void) { return frank_input_keyboard() == FRANK_KBD_USB; }
