// What input.cpp needs from the platform: the board's devices (input_devices.cpp)
// or, on the PC, SDL (host/sdl).  Both feed process_kbd_report() and the VK queue.
#pragma once
#include <stdbool.h>
#include "tusb.h"                       // hid_keyboard_report_t, HID_KEY_*, KEYBOARD_MODIFIER_*
#include "frank/vkeys.h"                // namespace vk: VK_*, VirtualKeyItem, frank_vk_*

// The mouse, accumulated by input_devices.cpp's mouse_poll() (or SDL's on a PC).
namespace Mouse {
    extern bool    seen;
    extern bool    buttonL, buttonR, buttonM;
    extern int32_t x, y;            // y up-positive (pico-speccy's Kempston convention)
    extern uint8_t wheel;
}

// input.cpp: a pad's or the menu's own key, and a keyboard's key (the menu's
// repeat bookkeeping rides on the latter), into the VK queue.
void joyPushData(vk::VirtualKey virtualKey, bool down);
void kbdPushData(vk::VirtualKey virtualKey, bool down);

// The second NES pad's state (input_devices.cpp).
struct input_bits_t {
    bool a: true;
    bool b: true;
    bool select: true;
    bool start: true;
    bool right: true;
    bool left: true;
    bool up: true;
    bool down: true;
};
extern input_bits_t gamepad1_bits, gamepad2_bits;

// input.cpp
void process_kbd_report(hid_keyboard_report_t const *report, hid_keyboard_report_t const *prev_report);

// The platform
void input_devices_init(void);
bool input_devices_keyboard_mounted(void);
void repeat_me_for_input();             // called often; the VK queue's poll hook too
void repeat_handler(void);              // input.cpp: menu key repeat, every 150 ms
