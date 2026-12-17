<!-- Referenced from CLAUDE.md: details moved out of it on 2026-11-09, word for word. -->

# pico-amiga: the board, its video outputs and memory

## Host builds

- `build-host/pico-amiga` is the firmware itself on a PC (SDL2, like pico-speccy's
  host branch): `src/pico/main.c` + `input.cpp` built against `host/sdl/include`
  (Pico SDK stand-ins) and `host/sdl/*.cpp` (video/audio/input/psram over SDL,
  `host_fatfs.cpp` = the FatFs API over a folder, `--root`, default ~/pico-amiga,
  holding `amiga/kick.rom` etc. as on the card). Board-only code stays out of the
  files it compiles (`input_devices.cpp` is the board's, host_drivers.cpp the PC's).
  `PICO_AMIGA_SHOT=f.bmp:N` saves output frame N; `SDL_VIDEODRIVER=offscreen` runs it
  headless. `build-host/pico-amiga-host` remains the headless test bench.

## Board debugging

- Board debugging from VS Code (Cortex-Debug session, pico-speccy's local
  `picospec-tools` extension: it runs the open workspace's `tools/`, with the
  file names of `tools/pico-amiga-tools.json`): Ctrl+Alt+S / Ctrl+Alt+P =
  screenshot (`screenshot.gdb` dumps main.c's `fb`, `fb2png.py` expands it as
  `amiga_fb_line` does) to /tmp/pico-amiga_screen.png; Ctrl+Alt+M =
  `memdump.gdb` + `memdump.py`: /tmp/pico-amiga_dump.log (CPU, custom chips,
  code at PC via `build-host/m68kdis`, the copper list). All of chip / slow RAM
  only after `set $amiga_chip = 1` / `set $amiga_slow = 1` (seconds of halt).
  The two cores are separate GDB threads: a pause may stop core 1 alone, and a
  continue sent to core 0 left the HDMI core halted (black screen); the
  extension continues the threads that stopped.

## Drivers

- The SD card, FatFs, USB (TinyUSB 0.21 with pico-speccy's host patches), PS/2 and
  the NES pads are MURR's (`frank_storage`, `frank_input`). `src/pico/input_devices.cpp`
  turns `frank_input`'s events into what the menu takes (HID reports become
  virtual keys in `src/pico/input.cpp`, the pads push theirs, the `Mouse::` counters
  of `input_devices.h`);
  it sets the PS/2 keyboard's pin and the NES pads' pins at run time (the UART
  log, the ZERO2 DAC board, our pad wiring). The virtual-key queue is MURR's too
  (`frank/vkeys.h`: FabGL's `VK_*` vocabulary and the HID table, written afresh in
  2026-12 in place of FabGL's 3100 GPL lines; the joystick key maps on the card moved
  to `joykeys`, the numbering changed); the menu and input.cpp call `frank_vk_*`
  directly, nothing of pico-speccy's FabGL layer is left.
- The UART log is MURR's run-time console (`frank_console_uart_*`, `src/pico/dbg_uart.c`):
  printf into a ring sent by the UART's TX interrupt (heap 4 KB until PSRAM is up,
  then 8 KB at PSRAM hi + 48 KB), and the console protocol on DBG_UART_RX_PIN
  (`~C help~`, `~BOOT~` to reflash, `~RST~`), polled from the main loop. RX is
  GPIO 1 (MURM2 / PICO_PC / MURM: on PICO_PC and MURM the PS/2 keyboard has moved
  off it with the log on) or 21 (PICO_DV, ZERO2: there also the PCM5122's I2S data).
- The sound is MURR's too (`frank_audio`: PWM by DMA, I2S on PIO by DMA, the PCM5122
  board, HDMI), one output picked at boot (Audio > Output). `src/pico/audio_out.c`
  pumps it from a 1 ms alarm (core 0, in RAM): `audio_reader.h` reads the Paula ring
  at the output's rate (31300 Hz on PWM / I2S, 48 kHz on HDMI), steering its rate
  about the ring's fill, with the volume (Q8) and the DACs' half scale; MURR's ring
  (512 frames, HDMI's the same storage) is kept two DMA blocks deep (64 frames each:
  `FRANK_AUDIO_DMA_FRAMES`). Any output but HDMI leaves the link DVI (no data
  islands). The pins are ours (`frank_audio_set_pins`: a WS module's 40-42), I2S on
  pio2 (pio1 on MURM2_WS, whose pio2 is the NES pad's at GPIO 16-47); the PCM5122
  board is probed once before PS/2 takes its pins (`FRANK_AUDIO_HAT_WITH_PS2`).
  Boards and pins: `cmake/boards.cmake` (same names and GPIOs as pico-speccy).

## Releases

- Releases (pico-speccy's scheme): `./build_all.sh` (MURM MURM2 PICO_PC PICO_DV
  ZERO2, Release, CPU_MHZ 252 = a fresh card's clock, build-all/<BOARD>, UF2s to firmware/),
  `./check-release.sh` (heap = __HeapLimit - end per image, MURR's host tests, smoke),
  `./draft-release.sh [ver] [--prerelease] [--skip-build] [--notes f]` (gh
  release with the Downloads table of tools/release_downloads.py). Claude
  commands: /pre-release, /draft-release, /release, /getch, /update-readme.

## Video outputs, PSRAM, timing

- **540 MHz** (Options > Overclock, 2026-11-09, pico-speccy's scheme): 25.2 MHz
  is 540 / 21.4, so video_modes.c has 27 MHz twins of the standard modes at
  clk_sys 540 (PIO divider 2.0, HSTX clk_hstx 135 / 5, VGA / 20; CEA's 864 x 625
  and 856 x 525 lines) and 36 MHz ones for 800x600; Config::load forces the core
  to 1.80 V with it (pico-speccy's DVp2 corrupted SRAM at 1.60-1.70 V); the PSRAM
  SCK is 540 / 4 = 135 MHz, the proven ceiling (main.c's cap on the setting, the
  bring-up MURR's `frank_psram_init_cs`); the flash limit's divider follows
  as always (66 -> 60 MHz, `frank_clocks_apply`).
- PIO TMDS goes out by lookup, pico-speccy's scheme with a palette per line:
  a line is 416 entry numbers (one per two pixels), a DMA chain + a converter SM
  turn them into the entries' pin words. Core 1 builds lines two ahead, encoding
  only each new colour / hires pair of a line into its page (4 pages for 4 line
  buffers: a row's second line reuses the first's numbers). Since MURR's
  video v2 phase 3 (2026-12-11) the scanout is the SDK's LUT back-end
  (`external/murr/drivers/video/pio/hdmi_lut.c` + `tmds_lut.h`, our old
  video_pio.c and tmds_*.h moved there and are gone from this tree since phase 6; `FRANK_HDMI_BACKEND=lut` with the knobs
  in CMakeLists.txt: 4 pages of the 720-pixel picture, kernels for PAL8 / PAL4 at
  x1 and RGB444 at x2 only, the audio ring at 512 frames, which keeps PICO_DV's
  heap where video_pio.c had it, ~11 KB), pumped from core 1's loop in main.c
  (`frank_video_pump()` before each render step); -DVIDEO_LUT=ON runs the LUT on
  MURM2's HSTX pins for the bench. The entry window must be 64 KB-aligned: it is the
  `.hdmi_lut` section at ORIGIN(RAM), src/pico/ld/frank_ram_first.ld (MURR's
  linker script takes it in there; the SDK's `.bss.frank_video_lut` and the old
  `.bss.hdmi_lut_window` both). Entries come from tables of balanced character
  pairs (MURR's tmds_pio.h, tmds_pair.h); hires pairs of different colours use
  per-lane [16][16] tables whose second character may be off by up to 4 levels
  to keep each pair DC-balanced. The word format was checked bit-for-bit
  against pico-speccy's hdmi_pack3_pio / hdmi_pins_pio for the PICO_DV pin map;
  the SDK's `tests/tmds_lut_test` (build-host/tmds_test before, gone) decodes all 4096
  colours like a receiver and checks the lookup lines against the CPU encoder
  word for word, at our knob setting too (`tmds_lut_test_amiga`).
- **Video > Output > Mode** (video_modes.c, pico-speccy's VM_* numbers and timings in
  storage.nvs hdmi_vmode / vga_vmode): 640x480 at 60 Hz (default: not every display
  takes 50 Hz; a 320 x 240 window on the standard screen; Picture position moves
  it; the menu's surface Sf is the window), 720x480 at 60 Hz (360 x 240: 720x576's
  line, 504 lines), 800x600 at 60 Hz (VM 17, ours: framed, 625 lines at 37.8 / 50.4 /
  33.6 MHz, HDMI only - VGA's 800x600 is 60 Hz already), 720x576 at 50 Hz, 800x600
  at 50 Hz (framed). UiDesc.cpp describes each (refresh, how much is cut). Each
  scanout has its rows: HSTX needs a pixel clock of clk_sys / 5, 10, 15 or 20
  (800x600 at 50 Hz: 37.8 MHz at 378, 50.4 at 252/504); the PIO HDMI a divider of a
  whole or half number (800x600 at 50 Hz: 37.8 at 378, 33.6 at 504, none at 252), its
  lookup line a runtime tl_layout_t (MURR's tmds_lut.h: black borders are TL_E_BLACK); VGA runs 800x600 at VESA's 60 Hz (42 MHz, 1108 x
  628). A 50 Hz mode paces the emulation by its frames, 60 Hz by its lines in 20
  ms: a moving cut, as pico-speccy's V-Sync off. A new mode is kept only once
  confirmed: the commit writes the old ones to vmode_pending.nvs (F_VMODE) and the
  boot that finds it asks for 15 s, then reverts and reboots.
- **HSTX lines used no RAW_REPEAT / TMDS_REPEAT** (the old video_hstx.c): every control
  period is a RAW run, one word per pixel, as pico-speccy paces its blank lines; a
  black picture line is TMDS from a zero line. With RAW_REPEAT | 688 (640x480's
  blank-line back porch + width) the blank lines played ~300 px, the frame ran at
  63 Hz and no display locked (PCp2, MURM2: HSTX had never shown a picture); split
  into runs of 255 the stream fell apart. Lines/s per mode is the check.
  **Superseded (2026-12-11):** the HSTX boards now run MURR's scanout
  (video_frank.c; external/murr `drivers/video/hstx/psx_video.c`),
  whose command lists do use RAW_REPEAT (blank lines as one repeat of back porch +
  width, 756 at 720x576), and m2p2 shows the picture and plays the sound with it, in
  every mode of the menu, with scanlines and the picture position. So the 2026-10-29
  failure was in video_hstx.c's own lists, not in RAW_REPEAT as such; video_hstx.c
  is gone since video-v2 phase 6 (2026-12-13).
- **No DMA reads from PSRAM while the PIO TMDS scanout runs** (PICO_DV): the DMA
  has one read master, a PSRAM read stalls it for hundreds of ns, the video
  channel starves and HDMI drops (tried: a per-line bitplane prefetch, hires
  screens lost the picture). XIP streaming would not stall it but bypasses the
  write-back XIP cache, so it reads stale chip RAM.
  Nor CPU copies through the uncached alias (2026-11-05, reverted 35682bb): a
  line per plane cleaned out of the cache and read uncached at line start cost
  ~45 ns a byte (4.6 ms a frame for 8 AGA planes), saved 4.5 ms of cached reads,
  and the cleans slowed the CPU: Roots' heaviest part went 31 -> 25 fps.
- Firmware: PSRAM init runs QMI direct mode — nothing may fetch from flash on
  either core meanwhile, so it runs before core 1 starts and before USB.
- **A frame starts when the scanout is 70% into its picture** (main.c,
  `video_lines()`): there is one framebuffer, and started at the top, a frame
  of 18-20 ms crossed the beam mid-screen (a moving cut). From 70%, Denise paints
  every row after the scanout showed it and before it shows it again.
- **Core 0's CPU time is chip RAM latency**, not Musashi's arithmetic: the PC
  sampler (matched ELF; pcprof.py names a 64-byte bucket by the function at its
  start, so "m68k_read_memory_8" is read_memory_16/32) put ~45% of Roots'
  CPU-bound seconds in the data reads, the fetch window's reads and the dispatch
  loop (the 128 KB handler index in flash), ~170 cycles an instruction; the
  bitplane reads (dma_unit, 20% of the render-bound seconds) are the same PSRAM
  behind 8-byte XIP lines.  Debug > PC profiler is MURR's sampler since
  2026-12-14 (`frank_prof_*`, 4096 PCs at 200 us a run, core 0 and core 1 in
  turn, ~3 s each on the wire; `tools/pcprof.py [--core 1]` sums them by
  function and 64-byte bucket; the older bucket tables were pico-speccy's PcProf).
- **Check where AMIGA_HOT code lands** (`arm-none-eabi-nm`): a static AMIGA_HOT
  function inlined into a flash caller runs from flash. run_line sat inside
  amiga_run_frame that way (now noinline), the blits inside blitter.c's start().

## What an XIP miss on PSRAM costs (PICO_DV, 504 MHz, SCK 126 MHz, 2026-11-10)

The UART log's boot line `PSRAM ns/line` (board.c board_psram_bench, built with -DPSRAM_BENCH=1: ns per
8-byte XIP line over 32 KB of chip RAM, loop included): lines in address order
with clean victims **141**; eight streams taking turns (bitplane DMA's order)
**270**; in order with most victims dirty **260**; a word written per line **330**;
the uncached alias in order 153 (no better than the cache), one word per line
209; QMI COOLDOWN 0: 263 / 400, COOLDOWN 3 as 1.  So misses in address order do
continue one transfer (COOLDOWN works for cache fills), a transfer of its own is
~270, and a dirty victim adds a write-back and breaks the run.  The cache does
not replace LRU: after 32 KB read in order, a pass over the last 16 KB still
averaged 85 ns a line.  The heavy A1200 scenes pay 450-510 ns a line (Roots'
title: 22k lines of planes a drawn frame in ~10 ms; its sprite part: the
copper's list) - out-of-order fills with dirty victims.  Reading a line's planes
in address order did not lower that on the board the same day (emulation.md),
for a reason not found.

## SRAM map (PICO_DV, 2026-11-09, `nm -S --size-sort`)

Of 520 KB: framebuffer `fb` 245 KB (288 rows x 852 B: mode, 64-colour palette,
720 B of pixels), the PIO HDMI entry window 34 KB, `audio_ring` 16 KB (130 ms;
the reader's target is 80 ms), the bitplane word ring `ws` 16 KB (25 lines of
lead at 8 planes), TMDS tables `tab_mix` 12 KB + `tab_gb` 4 KB, the TMDS map `tl`
8.6 KB, the event queue `evq` 8 KB, Denise's colour map 8 KB, Musashi's handler
table 7.9 KB + cycles 2 KB, `banks` 5 KB, `items` 4 KB, `pf_ring` 4 KB, core 1
stacks 6 KB; SRAM code 81 KB (378 handlers = 32 KB, the rest denise / video /
scheduler); heap ~25 KB.  What could be freed: the rows a 480-line mode never
shows (48 x 852 B = 41 KB, mode-dependent), `evq` at 512 events (4 KB), the
load test's scratch line (1 KB), 4 B per bank (1 KB).  The pico-speccy hot-page
pool (8 KB SRAM frames holding the guest's hottest PSRAM pages, every chip RAM
consumer going through one page resolver) needs 16-32 KB to matter, i.e. a
smaller framebuffer - which the owner ruled out (2026-11-09).

Freed instead (2026-11-09): Musashi's two hot handler sets share one SRAM window
as ld overlays (`src/pico/ld/frank_post_bss.ld`, taken in after .bss by
MURR's linker script; m68kconf.h M68KI_HOT_SECTION; board_load_cpu_overlay()
copies the running CPU's set from flash at amiga_set_cpu; the heap starts at the
window's end): the window is the larger set, 20.7 KB, not the sum of 32 KB, and
the 68EC020's set can grow to the window for free.  The audio ring (16 KB) moved
to PSRAM at +2 MB + 32 KB (Paula writes it, the audio pump reads it, no DMA).
Heap on PICO_DV: 19 -> 50 KB.  (Before 2026-12-11 the fragments were pico-sdk
2.3 `.incl` overrides, which ninja did not track: a change needed the ELF
deleted.  MURR's `frank_linker_fragments()` adds them as link dependencies.)

**ZERO2's second USB host (2026-12-17, `ZERO2_PIO_USB`, on by default; a hub
with a receiver on it watched through OpenOCD):** MURR's `FRANK_USB_HOST=both`,
Pico-PIO-USB on GPIO28/29.  It takes a whole PIO: pio2, with the I2S moved to
pio1 beside PS/2 and the NES pads (27 of 32 instructions) - the board file's
pio1 would drop PS/2.  All of it runs from SRAM: 22.6 KB as it came, 13 KB with
its packet encoder and start-up built for size (the file's `-O3` pragma made
the encoder 5.6 KB) and the 160-byte encoded packet shared by the pending
transmits (`PIO_USB_TX_BUF_CNT=4`) instead of one in each of the 20 endpoints.
Building the rest for size gives 1.5 KB and is not an option: at `-Os` the
pico-sdk's inline PIO helpers become flash functions, `connection_check` and
`configure_fullspeed_host` run before every SOF, and a hub drops the port.
Paid for on ZERO2 only, by Musashi's SRAM window: 18.4 -> 10.1 KB, the coldest
handlers of each hot list left in flash (`M68KI_HOT_SMALL`,
tools/musashi_hot_small*.txt: the 68000's set then keeps 76-99.9% of a
workload's instructions in SRAM instead of 94.7-100%, the 68EC020's 83-98%
instead of 90-99.7% - Roots the least; not timed on the board).  Heap 10.1 KB
(check-release WARN), 5 KB of it used after boot.  The histograms behind it
showed the 68000's hot list, made from five workloads, covering 54-90% of ten
others: it was redone over 22 at the same size the same day (every board).
Three LUT pages instead of four were tried
and dropped (5.8 KB).  FatFs without a buffer
per FIL (`FF_FS_TINY=1`) gave every board 4.4 KB the same day.  PIO-USB needs
clk_sys a multiple of 12 MHz.  A device behind a hub needed four things in MURR:
the host's ACK two bit times after the device's EOP, as USB 2.0 7.1.18 asks (it
started in the EOP's J bit: a hub did not pass it on, the device NAKed the
status stage for good - 10 boots of 12 had a control transfer hung there, one
ended with no keyboard; 18 of 18 clean after); the no-response watchdog counts
only the root port's own device; the frame runs from a TIMER1 alarm of its own,
the handler in SRAM, waiting for the timer's tick (the SDK's alarm pool is flash
code behind a busy XIP cache: the SOF moved and the hub disabled the port,
status 0x0101 / C_PORT_ENABLE); and the hub driver enumerates a device again
when the hub has taken its port down.  A string request that never completes no
longer fails the enumeration.  Halting a core from the debugger stops the SOFs:
count boots with `reset run`, not with halts.

**The platform is MURR's (2026-12-11, `frank_firmware()`; bench-verified on m2p2
the same day):** its boot
constructor runs the boot guard (3 failed boots in a row enter BOOTSEL, a 16 s
watchdog until `frank_boot_ok()`, which main.c calls once the platform is up and
then stops the watchdog: the menu, a DMS, an LhA run longer than it allows) and
the SRAM heap (dlmalloc after .bss; `board_free_heap()` is `frank_sram_free()`;
the PSRAM is the machine's, not malloc's); main.c applies the card's clock,
voltage and flash / PSRAM speeds (`frank_clocks_apply`, `frank_psram_init_cs`:
FRANK_RUNTIME_BOARD), keeps clk_peri at our 300 MHz rule for the SD card, and
calls `frank_init()` (its boot log - the reset's cause, a crash's PC - goes into
the UART log).  Stacks: core 0 on the SDK's 8 KB region at the top of RAM
(`frank_linker_script STACK_KB 8`: it was 4 KB in SCRATCH_Y spilling into
SCRATCH_X), core 1 on 4 KB in main RAM (`FRANK_CORE1_STACK`).  The board header
is the SDK's generated one (`boards/gen/frank_m2.h` for MURM2, ...: the chip,
flash, PSRAM CS1, HDMI pins); the `_W` / `_WS` builds wait for the SDK's board
modifier.  A menu reboot is `frank_reboot_clean()` (PSRAM back to SPI first).
Heap on m2p2 (HSTX): 35.7 -> 29.7 KB (the 8 KB stack region, less the 3 KB of
clock.c / psram.c that ran from RAM).

Tried and reverted (2026-11-09, commits 4f97e37 / 83856a7): a fetch page pool -
3 x 8 KB of SRAM holding copies of the chip RAM pages the CPU runs from most,
the instruction fetch window pointing into them, every chip RAM writer writing
through, pages picked by PC samples once a frame.  Roots' zigzag part: the
CPU's samples were 92% on resident pages and XIP accesses fell 180k -> 150k a
frame, but XIP misses stayed at 12k a frame and `cpu` went 11.0 -> 12.0 ms: the
demo's code already lived in the 16 KB XIP cache, the misses are the CPU's data
and the DMA's, and the cost per instruction (~230 cycles) is Musashi's own
overhead.  A faster CPU needs that overhead cut, not a faster fetch.

## Measured

- Roots on the A1200 with the chip-bus model (2026-11-09 log, PROF1 = core 1):
  cpu 10-12 ms a frame (was 17-27).  The 8-plane hires parts (fps 36-38): core 0
  dma_unit 25% (rd 6-9 ms), core 1 tl_active 21%, spread_planes 11%, w_index +
  w_to_direct 8%, fill_bytes 7% (an outlined copy of the inline in flash, now
  AMIGA_HOT); the 8-plane lowres parts (fps 45): core 1 spread_planes + or32 +
  fetch_unit 31%, tl_active 14%, w_plain 9%.

- Host profile with AROS idling at its boot screen (hires, 4 planes): bitplane
  fetch/c2p ~50%, output ~20%, CPU ~10%. The renderer is the first thing to move
  to core 1 / optimize on the RP2350 (docs/PLAN.md, section 2).
- Firmware RAM (framebuffer 245 KB, colour map 8 KB, audio ring 16 KB, ~45 KB of SRAM code incl. 17 KB of Musashi handlers; DV adds TMDS
  tables/line buffers, of 520 KB): PICO_DV has ~8 KB between the end of .bss and
  __HeapLimit (2026-10-28, `nm` `end`); the old "~50 KB" was stale. That gap
  is the whole C/C++ heap (the menu's strings, the file browser): with ECS it
  fell to 5.4 KB and Devices > Floppy drives > DF0 panicked "Out of memory" on the board; the
  colour map's tag and index tables merged into one (-4 KB), the Win+F8
  band's pixels moved to PSRAM (16 KB at +2 MB, before the DMS area; a 2 MB
  PSRAM has no band) and the .m3u read through 256 bytes: 20.5 KB; System
  info's flash JEDEC read (hardware_flash) took 0.9 KB of it: 19.5 KB
  (2026-10-28); 13.9 KB by the 2026-10-30 HEAD before snapshots, 14.5 KB with
  them (their code is flash, their buffers the heap's while they run). Then
  VGA's 22 KB (pair LUT, templates) moved into the idle PIO HDMI entry window
  (`hdmi_spare()`: one scanout runs after boot) and the floppy's MFM track
  (12.4 KB, `amiga_config_t.track`) into PSRAM after the band (+2 MB + 16 KB; a
  2 MB PSRAM mallocs it), and the UART log's 4 KB ring is malloc'ed only when
  Debug > UART log is on: 52 KB on MURM / PICO_DV / ZERO2, 77 KB on MURM2 /
  PICO_PC (2026-10-30, ./check-release.sh). AGA (256 colours, LUTs, 8 plane pointers, the
  68EC020's handler set in flash) took it to 42 KB on MURM / PICO_DV (2026-11-05). Check `end` after adding SRAM code
  or tables.
- PICO_DV core 1 before the lookup scanout (Cannon Fodder, 504 MHz, ms per
  frame): CPU TMDS encoding 6.5, line IRQ 1.6, leaving Denise ~6 (the PERF
  line's `core1 render/irq/enc`).
