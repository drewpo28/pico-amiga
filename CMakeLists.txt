# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.1)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.1)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
# pico-amiga firmware (RP2350).  Host test bench: see host/CMakeLists.txt.
#
#   cmake -B build -DPICO_SDK_PATH=/path/to/pico-sdk [-DBOARD=MURM2|PICO_DV|...] [-DCPU_MHZ=378]
#   cmake --build build -j
# Boards: cmake/boards.cmake.
cmake_minimum_required(VERSION 3.13)

include(cmake/boards.cmake)          # before the SDK: it picks the board (MURR's PICO_BOARD)
# 16 MB of flash on every board: the built-in ROMs (cmake/roms.cmake) live there.
set(PICO_FLASH_SIZE_BYTES "16 * 1024 * 1024")
# TinyUSB is MURR's (0.21 with pico-speccy's host patches: cmake/board.cmake sets
# PICO_TINYUSB_PATH), as is the input driver on it (frank_input).
include(pico_sdk_import.cmake)
project(pico_amiga C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
pico_sdk_init()
# MURR (external/murr, docs/murr/): the platform and the video
# driver.  frank_firmware() below links the platform, sets its linker script and
# names the image; its libraries are INTERFACE ones, built into this target with
# its definitions (FRANK_CORE1_STACK below).
#
# The video is MURR's (docs/murr/video-v2.md; src/pico/video_frank.c): its line
# builder and HDMI audio ring. On the HSTX boards it is the SDK's HSTX scanout
# (MURM2 is the bench: m2p2); on the PIO boards (MURM, PICO_DV, ZERO2) the SDK's
# LUT back-end (FRANK_HDMI_BACKEND=lut, pumped from core 1's loop in main.c), its
# entry window first in RAM (src/pico/ld). The HDMI pins (PICO_PC's red / green
# pair swap included) are the SDK board header's.
# -DVIDEO_LUT=ON: the LUT back-end on an HSTX board (the same pins through the
# PIO): a bench A/B of the PIO boards' scanout on MURM2, nothing a release takes.
option(VIDEO_LUT "MURR's LUT HDMI on an HSTX board (a bench A/B)" OFF)
if(VIDEO_LUT AND VIDEO STREQUAL "HSTX")
    set(VIDEO PIO)
    message(STATUS "pico-amiga: VIDEO_LUT: the LUT back-end on the HSTX pins")
endif()
# One image for HDMI and VGA (the display pins probed at boot: video.c): MURR's
# auto output, its VGA through vga_scan on PIO (the colour modes: Video > Output >
# Colour) on pio0.
set(FRANK_VIDEO_OUT auto CACHE STRING "MURR video output (pico-amiga: HDMI and VGA in one image)" FORCE)
set(FRANK_VGA_BACKEND pio CACHE STRING "MURR VGA back-end (pico-amiga: PIO)" FORCE)
# Its line renderer (SRAM: PICO_DV's heap is the floor) for our lines only:
# PAL8 / PAL4 at x1, RGB444 at x2, no PWM.
add_compile_definitions(FRANK_PIO_VIDEO=0 FRANK_VGA_FORMATS=7 FRANK_VGA_SCALES=3 FRANK_VGA_SCAN_PWM=0)
# Video > Picture > CRT filter: the lines' column mask and the colour mix
# (frank_line_t.mask, frank_video_set_colour_mix: SRAM by back-end, docs/notes/board.md).
add_compile_definitions(FRANK_VIDEO_MASK=1)
if(VIDEO STREQUAL "PIO")
    set(FRANK_HDMI_BACKEND lut CACHE STRING "MURR HDMI back-end (pico-amiga: the LUT on PIO pins)" FORCE)
    # The LUT at the old video_pio.c's size (PICO_DV's heap is the floor, check-release.sh):
    # 4 pages of the 720-pixel picture (two lines of lead), the
    # kernels for our lines only (PAL8 / PAL4 at x1, RGB444 at x2), and the audio
    # ring at 512 frames (below, FRANK_HDMI_AUDIO_RING).
    set(FRANK_HDMI_LUT_PAGES 4 CACHE STRING "" FORCE)
    set(FRANK_HDMI_LUT_PIC_W 720 CACHE STRING "" FORCE)
    set(FRANK_HDMI_LUT_SCALES "1;2" CACHE STRING "" FORCE)
    set(FRANK_HDMI_LUT_FORMATS "pal8;pal4;rgb444" CACHE STRING "" FORCE)
    # The LUT's two state machines on pio0 (FRANK_PIO_VIDEO=0 above): pio1 is ours (the SD card, the PS/2 keyboard, the
    # NES pad, I2S), and the DV and MURM board files put the SDK's video on pio1
    # (PICO_DV: "No PIO state machines are available" at hdmi_start, seen over
    # SWD 2026-12-11).
endif()
add_subdirectory(${MURR_SUBMODULE} murr)

set(PORT_VERSION "0.1.2")
set(ROOT ${CMAKE_CURRENT_LIST_DIR})
include(cmake/amiga_core.cmake)
# The CPU's memory callbacks run in RAM (.time_critical.* is copied to SRAM).
target_compile_definitions(amiga_core PRIVATE
    "AMIGA_HOT=__attribute__((section(\".time_critical.amiga\")))"
    AMIGA_OVL=1    # Musashi's hot handler sets share one SRAM window (src/pico/ld, m68kconf.h)
    # The profile reads board_cycles()' counter in place (amiga_int.h, prof_switch).
    AMIGA_PROF_CYCCNT=0xE0001004u)
# The PIO boards: Denise's playfield ring (4 KB) in SCRATCH_X, which MURR's linker
# script leaves empty there (core 1's stack is in SCRATCH_Y, core 0's at the top of
# main RAM): 4 KB more heap, PICO_DV's 8.9 -> 13 KB (its Snapshots menu panicked
# "Out of memory" at 8.9). HSTX keeps 1.9 KB of its scanout in SCRATCH_X.
# ZERO2 with its PIO-USB host (13 KB of SRAM): the coldest 8 KB of Musashi's hot
# handlers stay in flash (tools/musashi_hot_small*.txt, m68kconf.h).
if(CARRIER STREQUAL "ZERO2" AND ZERO2_PIO_USB)
    target_compile_definitions(amiga_core PRIVATE M68KI_HOT_SMALL=1)
endif()
if(VIDEO STREQUAL "PIO")
    target_compile_definitions(amiga_core PRIVATE
        "AMIGA_SCRATCH_X=__attribute__((section(\".scratch_x.amiga\")))")
endif()

include(cmake/fatfs.cmake)

add_executable(pico-amiga
    src/pico/main.c
    src/pico/audio_out.c
    src/pico/board.c
    src/pico/dbg_uart.c
    src/pico/perf_log.c
    src/pico/video.c
    src/pico/video_modes.c
    src/pico/input.cpp
    src/pico/machine.cpp
    src/pico/snapshot.cpp
    src/pico/dms.c
    src/pico/lha.c
    src/pico/ffs.c
    src/pico/whdboot.c
    src/pico/cdimage.c
    src/pico/roms.c
    src/pico/input_devices.cpp
    # The menu (pico-speccy's nm:: UI) and the settings.
    src/pico/app/Config.cpp
    src/pico/ui/UiNav.cpp
    src/pico/ui/UiRender.cpp
    src/pico/ui/UiGfx.cpp
    src/pico/ui/UiFont.cpp
    src/pico/ui/UiFontCyr.cpp
    src/pico/ui/UiDialog.cpp
    src/pico/ui/UiBrowser.cpp
    src/pico/ui/UiStage.cpp
    src/pico/ui/UiTree.cpp
    src/pico/ui/UiSnap.cpp
    src/pico/ui/UiJoy.cpp
    src/pico/ui/UiDesc.cpp
    src/pico/ui/UiLogo.c
    src/pico/ui/UiPlatform.cpp
    src/pico/ui/UiStats.cpp
)
include(cmake/roms.cmake)
amiga_builtin_roms(pico-amiga)
if(VIDEO STREQUAL "PIO")
    target_compile_definitions(pico-amiga PRIVATE VIDEO_PIO=1)   # the menu's PIO-only rows, VGA's spare
endif()
target_sources(pico-amiga PRIVATE src/pico/video_frank.c)   # HDMI and VGA (MURR's)
target_link_libraries(pico-amiga frank_video frank_input frank_audio)
# MURR's input as our drivers had it: no PS/2 mouse (its pins are the NES pad's on
# MURM and the UART log's on MURM2), PS/2 and the NES pads on pio1 (pio0 is the
# video's). Each modifier key its own (the right Amiga key, the right Alt) is MURR's
# default since ada96af.
target_compile_definitions(pico-amiga PRIVATE FRANK_INPUT_NO_MOUSE=1
    FRANK_PIO_PS2=1 FRANK_PIO_NESPAD=${NESPAD_PIO_NUM})
# MURR's sound (audio_out.c pumps it): one 512-frame ring for every output (HDMI's
# is the same storage: 10.7 ms at 48 kHz), 64-frame DMA blocks (I2S, PWM), the
# PCM5122 board probed before PS/2 takes its pins (ZERO2: the keyboard then moves).
# I2S on pio2, beside nothing; on MURM2_WS pio2 is the NES pad's at GPIO 16-47
# and the DAC is on 9-11: pio1 there.
if(NESPAD_PIO_NUM EQUAL 2 OR FRANK_USB_HOST STREQUAL "both")   # ZERO2: pio2 is PIO-USB's
    set(I2S_PIO_NUM 1)
else()
    set(I2S_PIO_NUM 2)
endif()
target_compile_definitions(pico-amiga PRIVATE FRANK_AUDIO_RING=512 FRANK_HDMI_AUDIO_RING=512
    FRANK_AUDIO_DMA_FRAMES=64 FRANK_AUDIO_HAT_WITH_PS2=1 FRANK_PIO_I2S=${I2S_PIO_NUM}
    FRANK_CONSOLE_LINE=128)   # the UART console's command line (~C cmd~): 2 x 1 KB by default
target_include_directories(pico-amiga PRIVATE src/pico src/pico/ui external)
target_compile_definitions(pico-amiga PRIVATE ${BOARD_DEFS}
    CPU_MHZ=${CPU_MHZ} PORT_VERSION="${PORT_VERSION}" CONFIG_BOARD_TAG="${BOARD_TAG}"
    # MURR's platform, built into this target: the SDK board header's clock
    # macro is our default (the card's setting runs; FRANK_RUNTIME_BOARD), core 1's
    # stack the 4 KB the scanout and the renderer were measured on (16 by default)
    # in SCRATCH_Y (a bank nothing else uses; core 0's is the SDK's region at the
    # top of main RAM, so nothing spills into it: 4 KB of heap back, DV's floor),
    # and the boot guard (3 failed boots -> BOOTSEL, a 16 s watchdog until
    # frank_boot_ok(); main.c stops the watchdog there: the menu, a DMS unpacked
    # and an LhA extracted run longer than it allows).
    FRANK_CPU_MHZ=${CPU_MHZ} FRANK_CORE1_STACK=4096
    "FRANK_CORE1_STACK_SECTION=\".scratch_y.core1_stack\"" FRANK_RUNTIME_BOOT_GUARD=1)
# A test build that logs from the first boot (Debug > UART log defaults to on).
option(DBG_UART_DEFAULT_ON "Debug > UART log on by default" OFF)
if(DBG_UART_DEFAULT_ON)
    target_compile_definitions(pico-amiga PRIVATE DBG_UART_DEFAULT=1)
endif()
# MURR's SD driver and FatFs (frank_storage) as external/fatfs and pico-speccy's
# sdcard.c were: our FatFs options, the CRC the card sends with a block not
# checked and a failed read not retried (the menu's card-gone probe wants it fast).
target_compile_definitions(pico-amiga PRIVATE ${AMIGA_FATFS_DEFS}
    SDCARD_READ_CRC=0 SDCARD_READ_RETRIES=1)
target_compile_options(pico-amiga PRIVATE -Wall -Wextra -Wno-unused-parameter)
# Third-party code (MURR's): keep its warnings out of ours.
set_source_files_properties(
    ${MURR_SUBMODULE}/drivers/input/ps2/ps2.c ${MURR_SUBMODULE}/drivers/input/usbhid/xinput_host.c
    PROPERTIES COMPILE_OPTIONS "-w")
# The menu's node/option tables leave trailing fields to their zero default (the
# pico-speccy style), its labels are cut to fit on purpose (snprintf).
file(GLOB UI_SRC ${CMAKE_CURRENT_LIST_DIR}/src/pico/ui/*.cpp)
set_source_files_properties(${UI_SRC} src/pico/app/Config.cpp src/pico/input.cpp
    PROPERTIES COMPILE_OPTIONS "-Wno-missing-field-initializers;-Wno-sign-compare;-Wno-format-truncation")
target_link_libraries(pico-amiga
    amiga_core
    frank_storage
    pico_stdlib pico_multicore
    hardware_clocks hardware_dma hardware_pwm hardware_vreg hardware_pio hardware_i2c
    hardware_adc hardware_flash hardware_exception
)
# MURR: the platform (frank_platform), no stdio (FRANK_CONSOLE none), the
# linker script with an 8 KB main stack (ours was 4 KB in SCRATCH_Y spilling into
# SCRATCH_X; core 1's 4 KB is FRANK_CORE1_STACK above) and our two fragments
# (src/pico/ld: the PIO HDMI's entry window first in RAM, Musashi's handler overlay
# after .bss), the image named below as before.
frank_firmware(pico-amiga NAME amiga)
frank_linker_script(pico-amiga STACK_KB 8)
frank_linker_fragments(pico-amiga ${CMAKE_CURRENT_LIST_DIR}/src/pico/ld)
set_target_properties(pico-amiga PROPERTIES OUTPUT_NAME "${BOARD_TAG}-amiga-${PORT_VERSION}")
