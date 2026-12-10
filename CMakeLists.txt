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

include(cmake/boards.cmake)          # before the SDK: it picks PICO_BOARD
# 16 MB of flash on every board: the built-in ROMs (cmake/roms.cmake) live there.
set(PICO_FLASH_SIZE_BYTES "16 * 1024 * 1024")
# TinyUSB 0.21 (pico-speccy's copy): its host stack and xinput_host.c are what the
# input drivers were tuned against. Must be set before pico_sdk_init().
set(PICO_TINYUSB_PATH ${CMAKE_CURRENT_LIST_DIR}/external/tinyusb)
include(pico_sdk_import.cmake)
project(pico_amiga C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
pico_sdk_init()

set(PORT_VERSION "0.1.1")
set(ROOT ${CMAKE_CURRENT_LIST_DIR})
include(cmake/amiga_core.cmake)
# The CPU's memory callbacks run in RAM (.time_critical.* is copied to SRAM).
target_compile_definitions(amiga_core PRIVATE
    "AMIGA_HOT=__attribute__((section(\".time_critical.amiga\")))"
    AMIGA_OVL=1    # Musashi's hot handler sets share one SRAM window (src/pico/ld, m68kconf.h)
    # The profile reads board_cycles()' counter in place (amiga_int.h, prof_switch).
    AMIGA_PROF_CYCCNT=0xE0001004u)

include(external/fatfs/fatfs.cmake)
include(src/pico/drivers/sdcard/sdcard.cmake)

add_executable(pico-amiga
    src/pico/main.c
    src/pico/audio_out.c
    src/pico/board.c
    src/pico/dbg_uart.c
    src/pico/perf_log.c
    src/pico/video.c
    src/pico/video_modes.c
    src/pico/video_vga.c
    src/pico/clock.c
    src/pico/psram.c
    src/pico/usb_disk_stub.c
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
    # Input drivers from pico-speccy (PICO-AMIGA: marks local changes).
    src/pico/drivers/usbhost/hid_app.cpp
    src/pico/drivers/usbhost/joy_hid.cpp
    src/pico/drivers/usbhost/xinput_host.c
    src/pico/drivers/usbhost/hid_ri.c
    src/pico/drivers/usbhost/hid_rip.c
    src/pico/drivers/input/keyboard.cpp
    src/pico/drivers/input/codepages.cpp
    src/pico/drivers/ps2kbd/ps2kbd_mrmltr.cpp
    src/pico/drivers/nespad/nespad.cpp
    # Audio drivers from pico-speccy.
    src/pico/drivers/audio/audio.c
    src/pico/drivers/audio/pcm5122_init.c
)
include(cmake/roms.cmake)
amiga_builtin_roms(pico-amiga)
pico_generate_pio_header(pico-amiga ${CMAKE_CURRENT_LIST_DIR}/src/pico/drivers/ps2kbd/ps2kbd_mrmltr.pio)
pico_generate_pio_header(pico-amiga ${CMAKE_CURRENT_LIST_DIR}/src/pico/drivers/audio/audio_i2s.pio)
# HDMI on the HSTX boards through frank-sdk's video driver (external/frank-sdk,
# docs/frank-sdk/video-v2.md): its scanout and line builder in place of
# video_hstx.c, its HDMI audio ring in place of hdmi_audio.c (src/pico/video_frank.c).
# Only the video library and the board header are taken; clocks, PSRAM and the
# linker script stay ours for now.  On by default for the HSTX boards (MURM2 is
# the bench: m2p2); -DVIDEO_FRANK=OFF builds video_hstx.c for the A/B.
if(VIDEO STREQUAL "HSTX")
    set(_video_frank_default ON)
else()
    set(_video_frank_default OFF)
endif()
option(VIDEO_FRANK "HDMI through frank-sdk's video driver (HSTX boards)" ${_video_frank_default})
if(VIDEO STREQUAL "PIO")
    target_sources(pico-amiga PRIVATE src/pico/video_pio.c src/pico/hdmi_audio.c)
    target_compile_definitions(pico-amiga PRIVATE VIDEO_PIO=1)   # the menu's PIO-only rows
    pico_generate_pio_header(pico-amiga ${CMAKE_CURRENT_LIST_DIR}/src/pico/tmds.pio)
    target_link_libraries(pico-amiga PRIVATE hardware_pio)
elseif(VIDEO_FRANK)
    set(FRANK_SDK ${CMAKE_CURRENT_LIST_DIR}/external/frank-sdk)
    if(NOT EXISTS ${FRANK_SDK}/drivers/video/frank_video.c)
        message(FATAL_ERROR "external/frank-sdk is empty: git submodule update --init")
    endif()
    set(FRANK_VIDEO_SRC
        ${FRANK_SDK}/drivers/video/frank_video.c
        ${FRANK_SDK}/drivers/video/frank_video_modes.c
        ${FRANK_SDK}/drivers/video/hstx/psx_video.c
        ${FRANK_SDK}/drivers/video/hstx/hstx_packet.c
        ${FRANK_SDK}/drivers/video/hstx/hstx_data_island_queue.c)
    target_sources(pico-amiga PRIVATE src/pico/video_frank.c ${FRANK_VIDEO_SRC})
    target_include_directories(pico-amiga PRIVATE
        ${FRANK_SDK}/drivers/video/include ${FRANK_SDK}/drivers/video/hstx)
    # What the SDK's generated board header (boards/gen/frank_pc.h, frank_m2.h)
    # would say of the HDMI pins, given by hand: our PICO_BOARD stays, and that
    # header sets the chip and flash too.  Its clock macro is our CPU_MHZ.
    target_compile_definitions(pico-amiga PRIVATE VIDEO_FRANK=1 FRANK_CPU_MHZ=${CPU_MHZ}
        FRANK_VIDEO_HDMI_BACKEND_HSTX=1 FRANK_VIDEO_HDMI_BASE=12 FRANK_VIDEO_HDMI_CLK=12
        FRANK_VIDEO_HDMI_DATA=14 FRANK_VIDEO_HDMI_RGB_NOT_BGR=1 FRANK_VIDEO_HDMI_INVERT_PAIRS=1)
    if(CARRIER STREQUAL "PICO_PC")
        # PICO_PC's connector wires the red and green pairs the other way round
        # (video_hstx.c's lane_bit, pico-speccy's HDMI_PINMAP_SWAP_RG): the pairs
        # from GPIO12 are clock, blue, red, green, N first, as frank-sdk's
        # boards/pc.yaml (video.hdmi.pairs) says too.
        target_compile_definitions(pico-amiga PRIVATE FRANK_VIDEO_HDMI_HAS_PAIRS=1
            FRANK_VIDEO_HDMI_PAIR0_LANE=3 FRANK_VIDEO_HDMI_PAIR0_PFIRST=0
            FRANK_VIDEO_HDMI_PAIR1_LANE=0 FRANK_VIDEO_HDMI_PAIR1_PFIRST=0
            FRANK_VIDEO_HDMI_PAIR2_LANE=2 FRANK_VIDEO_HDMI_PAIR2_PFIRST=0
            FRANK_VIDEO_HDMI_PAIR3_LANE=1 FRANK_VIDEO_HDMI_PAIR3_PFIRST=0)
    endif()
else()
    target_sources(pico-amiga PRIVATE src/pico/video_hstx.c src/pico/hdmi_audio.c)
endif()
target_include_directories(pico-amiga PRIVATE src/pico src/pico/ui src/pico/drivers
    src/pico/drivers/usbhost src/pico/drivers/input external)
target_compile_definitions(pico-amiga PRIVATE ${BOARD_DEFS}
    CPU_MHZ=${CPU_MHZ} PORT_VERSION="${PORT_VERSION}" CONFIG_BOARD_TAG="${BOARD_TAG}")
# A test build that logs from the first boot (Debug > UART log defaults to on).
option(DBG_UART_DEFAULT_ON "Debug > UART log on by default" OFF)
if(DBG_UART_DEFAULT_ON)
    target_compile_definitions(pico-amiga PRIVATE DBG_UART_DEFAULT=1)
endif()
target_compile_definitions(sdcard INTERFACE ${BOARD_DEFS})
target_compile_options(pico-amiga PRIVATE -Wall -Wextra -Wno-unused-parameter)
# Third-party code (pico-speccy's drivers): keep its warnings out of ours.
set_source_files_properties(
    src/pico/drivers/usbhost/hid_app.cpp src/pico/drivers/usbhost/joy_hid.cpp
    src/pico/drivers/usbhost/xinput_host.c src/pico/drivers/usbhost/hid_ri.c
    src/pico/drivers/usbhost/hid_rip.c src/pico/drivers/input/keyboard.cpp
    src/pico/drivers/input/codepages.cpp src/pico/drivers/ps2kbd/ps2kbd_mrmltr.cpp
    src/pico/drivers/nespad/nespad.cpp
    src/pico/drivers/audio/audio.c src/pico/drivers/audio/pcm5122_init.c
    PROPERTIES COMPILE_OPTIONS "-w")
# The menu's node/option tables leave trailing fields to their zero default (the
# pico-speccy style), its labels are cut to fit on purpose (snprintf), and
# pico-speccy's codepages.h compares int with unsigned.
file(GLOB UI_SRC ${CMAKE_CURRENT_LIST_DIR}/src/pico/ui/*.cpp)
set_source_files_properties(${UI_SRC} src/pico/app/Config.cpp src/pico/input.cpp
    PROPERTIES COMPILE_OPTIONS "-Wno-missing-field-initializers;-Wno-sign-compare;-Wno-format-truncation")
target_link_libraries(pico-amiga PRIVATE
    amiga_core
    sdcard fatfs
    pico_stdlib pico_multicore
    hardware_clocks hardware_dma hardware_pwm hardware_vreg hardware_pio hardware_i2c
    hardware_adc hardware_flash hardware_exception
    tinyusb_host
)
set_target_properties(pico-amiga PROPERTIES OUTPUT_NAME "${BOARD_TAG}-amiga-${PORT_VERSION}")
pico_enable_stdio_uart(pico-amiga 0)
pico_enable_stdio_usb(pico-amiga 0)
# The PIO HDMI's entry window first in RAM (src/pico/ld/section_ram_vector_table.incl).
pico_add_linker_script_override_path(pico-amiga ${CMAKE_CURRENT_LIST_DIR}/src/pico/ld
    FILES section_ram_vector_table.incl)
pico_add_extra_outputs(pico-amiga)
