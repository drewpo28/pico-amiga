#pragma once
// Debug > UART log: a 115200 8N1 console on the board's DBG_UART_TX_PIN
// (pico-speccy's pins), carrying everything the firmware printf()s, and MURR's
// console protocol on DBG_UART_RX_PIN (~BOOT~, ~RST~, ~C help~). A reboot-class
// setting: on boards where the pin is the PS/2 clock the keyboard moves to
// DBG_UART_KBD_CLOCK_PIN at boot.  MURR's frank_console_uart_* underneath.
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Start the console if `want` and the board has a pin; call after the overclock
// (the baud rate comes from clk_peri). True when it runs.
bool dbg_uart_start(bool want);
bool dbg_uart_active(void);
// The console's input (the protocol): call from the main loop.
void dbg_uart_poll(void);
// Boot debugging (a DBG_UART_DEFAULT_ON build): everything out, waiting for it;
// the baud rate again after a clock change (clk_peri follows clk_sys); the pins
// back after the PSRAM probe tried the log's pin.
void dbg_uart_flush(void);
void dbg_uart_reclock(void);
void dbg_uart_pins(void);
// The ring moved to `mem` (PSRAM, once it is up; `size` a power of two) and the
// heap's given back: the menu's heap on PICO_DV is ~12 KB, and with the log on
// the Snapshots list had too little of it left ("Out of memory").
void dbg_uart_move_ring(void *mem, uint32_t size);
#define DBG_UART_RING 4096u

// Once a second while the console runs: emulated frame time, FPS and the
// profiler's split, one line ("PERF ..."). Call after every amiga_run_frame().
void perf_log_frame(uint32_t emu_us, bool skipped);   // skipped: the frame was not drawn
void perf_log_throttle(unsigned t8);   // the fast RAM throttle this frame (amiga_set_fast_throttle): the line's "thr"
// Debug > PC profiler: MURR's sampler, core 0 then core 1, each run's 4096 PCs
// printed between "PROF core N" / "PROF BEGIN" and "PROF END" (tools/pcprof.py).
bool perf_prof_set(bool on);          // false: no UART log to print them on

#ifdef __cplusplus
}
#endif
