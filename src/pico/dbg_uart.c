// Debug > UART log (dbg_uart.h) on MURR's run-time UART console
// (frank_console_uart_*): printf into a ring, out through the UART's TX
// interrupt, so a log line does not wait for the wire; the console protocol
// ("~BOOT~" to reflash, "~RST~", "~C help~") on DBG_UART_RX_PIN, read by
// frank_console_poll() from the main loop.  The ring comes from the heap when
// the log starts (with the log off, the default, its 4 KB stay the heap's) and
// moves to PSRAM once that is up (dbg_uart_move_ring).
#include "dbg_uart.h"
#include "frank/platform.h"

#ifndef DBG_UART_RX_PIN
#define DBG_UART_RX_PIN (-1)
#endif

bool dbg_uart_active(void) { return frank_console_uart_active(); }
void dbg_uart_flush(void) { frank_console_uart_flush(); }
void dbg_uart_reclock(void) { frank_console_uart_reclock(); }
void dbg_uart_pins(void) { frank_console_uart_pins(); }
void dbg_uart_move_ring(void *mem, uint32_t size) { frank_console_uart_move(mem, size); }

void dbg_uart_poll(void) {
    if (frank_console_uart_active()) frank_console_poll(NULL, NULL);
}

bool dbg_uart_start(bool want) {
#ifdef DBG_UART_TX_PIN
    if (want) frank_console_uart_start(DBG_UART_TX_PIN, DBG_UART_RX_PIN, 115200, NULL, DBG_UART_RING);
#else
    (void)want;
#endif
    return frank_console_uart_active();
}
