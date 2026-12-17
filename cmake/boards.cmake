# Board selection and pin maps, from pico-speccy's cmake/board.cmake and
# cmake/board-pins.cmake (same boards, same GPIO numbers).  Included BEFORE
# pico_sdk_import.cmake: it maps the board to MURR's (FRANK_BOARD), whose
# cmake/board.cmake then picks PICO_BOARD.  Outputs:
#   BOARD_TAG   firmware file-name prefix (pico-speccy's tags)
#   VIDEO       HDMI back-end: HSTX when the display is on GPIO 12-19
#               (MURR's HSTX scanout), PIO otherwise (MURR's LUT); video_frank.c
#   BOARD_DEFS  compile definitions for the firmware and its drivers
#
# Boards: MURM (Murmulator 1), MURM2, PICO_PC, PICO_DV, ZERO2 (Waveshare
# RP2350-PiZero), and the carriers with a W module plugged in:
#   *_W   stock Pico 2 W / Pimoroni Pico Plus 2 W (radio on GP23/24/25/29)
#   *_WS  Waveshare RP2350B-Plus-W (radio on GPIO36-39, GP26-28 -> GPIO40-42)
# The radio is not used; a W board only moves pins (not built until MURR
# has the modifier: below).  Every board needs QSPI PSRAM on the XIP CS1 pin
# (the SDK board file's psram.cs list, probed in order: 47 on an RP2350B module,
# 8 / 19 on an RP2350A carrier): chip RAM lives there.  MURM's PIO-SPI PSRAM (GP18-21) cannot be
# memory-mapped and is not used.
set(BOARD "MURM2" CACHE STRING
    "Target board: MURM, MURM2, PICO_PC, PICO_DV, ZERO2, or MURM/MURM2/PICO_PC/PICO_DV + _W/_WS")
set(CPU_MHZ 252 CACHE STRING "System clock in MHz (252, 378 or 504)")

string(REGEX MATCH "_(W|WS)$" W_SUFFIX "${BOARD}")
string(REGEX REPLACE "_(W|WS)$" "" CARRIER "${BOARD}")
if(NOT CARRIER MATCHES "^(MURM|MURM2|PICO_PC|PICO_DV|ZERO2)$" OR (W_SUFFIX AND CARRIER STREQUAL "ZERO2"))
    message(FATAL_ERROR "BOARD=${BOARD}: supported boards are MURM, MURM2, PICO_PC, PICO_DV, ZERO2 "
        "and MURM/MURM2/PICO_PC/PICO_DV with _W or _WS")
endif()

# ---- board header: MURR's ----------------------------------------------------
# The platform (clocks, PSRAM, heap, linker script, boot guard) is MURR's
# (external/murr, docs/murr/drivers.md): its cmake/board.cmake picks the
# generated board header (boards/gen/frank_<id>.h: the chip, the flash, the PSRAM
# chip select, the HDMI pins) by FRANK_BOARD.  The W / WS modules are not a
# modifier there yet: they come with the network, which is done together with
# pico-speccy's migration (the radio pins: pico-speccy's boards/*_w*.h).
if(CARRIER STREQUAL "MURM")
    set(FRANK_BOARD M1 CACHE STRING "Board" FORCE)
elseif(CARRIER STREQUAL "MURM2")
    set(FRANK_BOARD M2 CACHE STRING "Board" FORCE)
elseif(CARRIER STREQUAL "PICO_PC")
    set(FRANK_BOARD PC CACHE STRING "Board" FORCE)
elseif(CARRIER STREQUAL "PICO_DV")
    set(FRANK_BOARD DV CACHE STRING "Board" FORCE)
else()
    set(FRANK_BOARD Z0 CACHE STRING "Board" FORCE)
endif()
if(W_SUFFIX)
    message(FATAL_ERROR "BOARD=${BOARD}: the _W / _WS modules are not in MURR yet (the board's "
        "modifier comes with its network support); build the carrier without the suffix")
endif()
# No SDK console: the log is Debug > UART log (dbg_uart.c, a run-time setting on a
# pin the PS/2 keyboard may share), USB is the input host (MURR's frank_input).  The clock,
# the PSRAM speed and the core voltage are the card's settings: the SDK's boot does
# nothing board-specific (FRANK_RUNTIME_BOARD), main.c applies them.
set(FRANK_CONSOLE none CACHE STRING "MURR console (none: dbg_uart.c is the log)")
# ZERO2: both USB-C sockets are hosts (MURR's "both": the native port and
# Pico-PIO-USB on GPIO28/29).  PIO-USB takes a whole PIO: pio2, with the I2S
# moved to pio1 beside PS/2 and the NES pads (12 + 7 + 8 of 32 instructions,
# 3 state machines) - the board file's pio1 would cost the PS/2 keyboard.
option(ZERO2_PIO_USB "ZERO2: the PIO-USB socket as a second USB host" ON)
if(CARRIER STREQUAL "ZERO2" AND ZERO2_PIO_USB)
    set(FRANK_USB_HOST both CACHE STRING "MURR USB host (native and PIO-USB)" FORCE)
    set(FRANK_PIO_PIO_USB 2)
else()
    set(FRANK_USB_HOST native CACHE STRING "MURR USB host (the native port)" FORCE)
endif()
set(FRANK_RUNTIME_BOARD ON CACHE BOOL "MURR: the clock and PSRAM speed come from the settings")
set(MURR_SUBMODULE ${CMAKE_CURRENT_LIST_DIR}/../external/murr)
if(NOT EXISTS ${MURR_SUBMODULE}/cmake/board.cmake)
    message(FATAL_ERROR "external/murr is empty: git submodule update --init")
endif()
include(${MURR_SUBMODULE}/cmake/board.cmake)

# ---- W module pin moves ----------------------------------------------------------
# W_HDR26..28: what the Pico header positions GP26/27/28 carry.
if(W_SUFFIX STREQUAL "_WS")
    set(W_HDR26 40)
    set(W_HDR27 41)
    set(W_HDR28 42)
    set(W_LED_PIN 23)               # LED2
elseif(W_SUFFIX STREQUAL "_W")
    set(W_HDR26 26)
    set(W_HDR27 27)
    set(W_HDR28 28)
    set(W_LED_PIN 255)              # the LED is on the radio (WL_GPIO0)
else()
    set(W_HDR26 26)
    set(W_HDR27 27)
    set(W_HDR28 28)
    set(W_LED_PIN 25)
endif()

# ---- tag ---------------------------------------------------------------------------
# The PSRAM's CS1 pins are the SDK board file's (FRANK_PSRAM_CS_LIST, in probe
# order; frank_psram_probe() skips the pins this chip package lacks).
if(CARRIER STREQUAL "MURM")
    set(BOARD_TAG "m1p2")
elseif(CARRIER STREQUAL "MURM2")
    set(BOARD_TAG "m2p2")
elseif(CARRIER STREQUAL "PICO_PC")
    set(BOARD_TAG "PCp2")
elseif(CARRIER STREQUAL "PICO_DV")
    set(BOARD_TAG "DVp2")
else()
    set(BOARD_TAG "z0p2")
endif()
if(W_SUFFIX STREQUAL "_WS")
    string(APPEND BOARD_TAG "ws")
elseif(W_SUFFIX STREQUAL "_W")
    string(APPEND BOARD_TAG "w")
endif()

# ---- pins ------------------------------------------------------------------------
if(CARRIER STREQUAL "MURM2")
    set(VIDEO HSTX)
    set(BOARD_DEFS
        MURM2=1
        KBD_CLOCK_PIN=2 KBD_DATA_PIN=3
        DBG_UART_TX_PIN=0 DBG_UART_RX_PIN=1   # Debug > UART log: UART0, free pins
        I2S_DATA_PIO=9 I2S_BCK_PIO=10 I2S_LCK_PIO=11
        PWM_PIN0=10 PWM_PIN1=11
        USE_NESPAD NES_GPIO_CLK=20 NES_GPIO_LAT=21 NES_GPIO_DATA=${W_HDR26}   # joy2: +1
        VGA_BASE_PIN=12 HDMI_BASE_PIN=12)
elseif(CARRIER STREQUAL "PICO_PC")
    set(VIDEO HSTX)
    set(BOARD_DEFS
        PICO_PC=1
        KBD_CLOCK_PIN=0 KBD_DATA_PIN=1
        # UART log on the DBG1 header (UART0); GP0 is the PS/2 clock, so the
        # keyboard moves to the free pair GP10/11 while the log is on.
        DBG_UART_TX_PIN=0 DBG_UART_RX_PIN=1 DBG_UART_KBD_CLOCK_PIN=10
        # No I2S on this board (all three pins equal = "unsupported").
        I2S_DATA_PIO=${W_HDR26} I2S_BCK_PIO=${W_HDR26} I2S_LCK_PIO=${W_HDR26}
        PWM_PIN0=${W_HDR27} PWM_PIN1=${W_HDR28}
        USE_NESPAD NES_GPIO_CLK=5 NES_GPIO_LAT=9 NES_GPIO_DATA=20 NES_GPIO_DATA2=21
        VGA_BASE_PIN=12 HDMI_BASE_PIN=12)
elseif(CARRIER STREQUAL "PICO_DV")
    # Pimoroni Pico DV Demo Base: HDMI clock on GPIO 6/7, data 8-13 (not HSTX
    # pins); the SD card is on PIO SPI (pio1).
    set(VIDEO PIO)
    set(BOARD_DEFS
        PICO_DV=1
        KBD_CLOCK_PIN=14 KBD_DATA_PIN=15
        DBG_UART_TX_PIN=20 DBG_UART_RX_PIN=21 # UART log: UART1 (UXT1-3)
        I2S_DATA_PIO=${W_HDR26} I2S_BCK_PIO=${W_HDR27} I2S_LCK_PIO=${W_HDR28}
        PWM_PIN0=${W_HDR26} PWM_PIN1=${W_HDR27}
        FRANK_PIO_SD=1                        # the SD card on pio1 (the board file: pio0, the video's)
        NES_GPIO_CLK=8 NES_GPIO_LAT=9 NES_GPIO_DATA=20 NES_GPIO_DATA2=21   # no USE_NESPAD
        VGA_BASE_PIN=6 HDMI_BASE_PIN=6)
elseif(CARRIER STREQUAL "ZERO2")
    # Display on GPIO 32-39: the PIO block runs with gpio_base 16.
    set(VIDEO PIO)
    set(BOARD_DEFS
        ZERO2=1
        DBG_UART_TX_PIN=20 DBG_UART_RX_PIN=21 # UART log: UART1 (RX is the HAT's I2S data when fitted)
        # PS/2 moves to the ALT pair when the PCM5122 board (I2C on 2/3) is fitted.
        KBD_CLOCK_PIN=2 KBD_DATA_PIN=3 KBD_ALT_CLOCK_PIN=14 KBD_ALT_DATA_PIN=15
        PCM5122_I2S_DATA=21 PCM5122_I2S_BCK=18 PCM5122_I2S_LCK=19
        PCM5122_I2C_SDA=2 PCM5122_I2C_SCL=3
        I2S_DATA_PIO=10 I2S_BCK_PIO=11 I2S_LCK_PIO=12
        PWM_PIN0=10 PWM_PIN1=11
        USE_NESPAD NES_GPIO_CLK=4 NES_GPIO_LAT=5 NES_GPIO_DATA=7 NES_GPIO_DATA2=8
        VGA_BASE_PIN=32 HDMI_BASE_PIN=32)
    set(W_LED_PIN 255)
else()  # MURM
    set(VIDEO PIO)
    set(BOARD_DEFS
        MURM=1
        KBD_CLOCK_PIN=0 KBD_DATA_PIN=1
        # UART log on the J6 header (UART0); GP0 is the PS/2 clock, so the
        # keyboard moves to GP16/17, which is the NES pad's data: the pad is off.
        DBG_UART_TX_PIN=0 DBG_UART_RX_PIN=1 DBG_UART_KBD_CLOCK_PIN=16 DBG_UART_NES_OFF
        I2S_DATA_PIO=${W_HDR26} I2S_BCK_PIO=${W_HDR27} I2S_LCK_PIO=${W_HDR28}
        PWM_PIN0=${W_HDR26} PWM_PIN1=${W_HDR27}
        USE_NESPAD NES_GPIO_CLK=14 NES_GPIO_LAT=15 NES_GPIO_DATA=16
        VGA_BASE_PIN=6 HDMI_BASE_PIN=6)
endif()
# MURM2_WS: the pad data pins land on GPIO40/41, beyond pio1's reach (PS/2 pins it
# to gpio_base 0), so the pad takes pio2 (unused: HSTX video, no radio driver).
set(NESPAD_PIO_NUM 1)
if(CARRIER STREQUAL "MURM2" AND W_SUFFIX STREQUAL "_WS")
    set(NESPAD_PIO_NUM 2)
endif()
list(APPEND BOARD_DEFS PICO_DEFAULT_LED_PIN=${W_LED_PIN})

message(STATUS "pico-amiga: board ${BOARD} (${BOARD_TAG}, MURR ${FRANK_BOARD}: ${PICO_BOARD}), ${VIDEO} video, ${CPU_MHZ} MHz")
