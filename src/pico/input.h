// Keyboards, mice and pads -> the Amiga (input.cpp).
#pragma once
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void input_init(void);               // USB host, PS/2 keyboard, NES pads
void input_poll(void);               // call often (several times per frame)
void input_frame(void);              // once per frame: keys, joystick and mouse into the Amiga
// A reset asked for since the last call: 0 none, 1 the keyboard's (F11, Shift+F12:
// Ctrl-Amiga-Amiga, the RAM stays), 2 the menu's (a power cycle: the RAM is
// cleared - a game started after another one must not find what that one left;
// Exolon's Cosmos crack ended in a guru after IK+).
int input_reset_requested(void);
void input_request_reset(void);      // the menu's "Reset the Amiga" and its "boot this" actions
bool input_keyboard_mounted(void);   // a USB keyboard is enumerated

#ifdef __cplusplus
}
#endif
