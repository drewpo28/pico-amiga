<!-- Referenced from CLAUDE.md: details moved out of it on 2026-11-09, word for word. -->

# pico-amiga: the menu, disks, machines and snapshots

## The menu (src/pico/ui/)

- `src/pico/ui/` is pico-speccy's nm:: menu (F12, WinUAE's key: F1..F10 are the
  Amiga's; Ctrl+F12 = DF0 browser, Shift+F12 or F11 = reset (soft: the RAM stays; the menu's Reset and its
  "boot this" actions clear it, `input_reset_requested()` 1 / 2), Win+F11 = reboot the
  board, asked with Yes the default - pico-speccy's F12; Win+F1 = System info, the
  board/memory/temperature page, pico-speccy's Alt+F1 - Alt is the Amiga's; Win+F5
  = Open file, pico-speccy's F5 browser: Enter opens a disk / .m3u / Kickstart, F5
  on a disk picks DF0..DF3, F9 makes a blank ADF, F1 on a disk shows what is on it
  (machine_disk_info: volume, filesystem, boot block, root, startup-sequence; a
  DMS is unpacked into the spare PSRAM slot after DF3's); a disk put into DF1..DF3 by hand
  survives set and DF0 changes, Drive::manual; Win+F8 = the performance band (FPS drawn/emulated, the drawn ones in orange while frames are being skipped),
  pico-speccy's F8, its summary with the drive's TR/SEC line - or the IDE hard
  disk's block, RD/WR and rate, whichever moved data last: amiga_ide_status). The drive icon
  (pico-speccy's FDD lamp, Video > Picture > Drive icon, top right; the hard disk's beside it) and the band
  (bottom) take the core's two overlay row ranges (amiga_set_overlay_rows(which,
  ..): one range spanning both would send every row through row_done). Its
  root follows pico-speccy's: Help, Machine, Devices (Floppy drives, Hard disk on a Gayle machine, Input), Video, ... The engine (UiNav, UiRender,
  UiDialog, UiFont, UiModel, the Stage mechanism) is kept close to pico-speccy, with
  `PICO-AMIGA:` notes; `UiGfx.cpp` draws 0x0RGB straight into the Amiga framebuffer,
  turning each row it touches into a DIRECT one (the scanout keeps showing it; the emulator is stopped while the menu runs, and its
  next frame repaints everything). The content is ours: `UiTree.cpp` (the tree),
  `UiStage.h` (the SettingId X-table, append only), `UiPlatform.*` (keys, reset,
  reboot), `app/Config.*` (settings in pico-speccy's storage.nvs format, at
  /.config/pico-amiga/<board tag>/storage.nvs). Check menu changes on the PC host:
  `PICO_AMIGA_KEYS=150:F12,200:Down,...` presses keys at output frames.
- Options > Overclock: Flash / PSRAM frequency store a limit (flash 33..133: 166 was
  168 MHz at 504; PSRAM 66..166, capped at 135); the rows show the SCK it gives at
  the CPU clock picked in the menu, applied or not (Stage::get; clk_sys / a whole divider,
  `flash_sck_khz` / `psram_sck_khz` in ui.h = MURR's rules), limits with the same
  SCK are one row. System info shows the SCKs read from the QMI. The flash has no
  fall-back (the code itself misreads: at 504 MHz / 168 MHz a lockup in the
  first flash fetch, seen over SWD 2026-12-16), so the boot after one that never
  reached `frank_boot_ok()` is a safe boot. Two signs: the card's note of clocks
  not booted with yet (`Config::clocksTrialBegin/End`: clocks_try.nvs before they
  are applied, clocks_ok.nvs once up; no writes for a known set), which survives
  any reset, and MURR's boot-guard count (`board_last_boot_failed`; a reset
  clears it). Safe: 252 MHz,
  1.60 V, flash and PSRAM <= 66 MHz through the `settings_*` getters, Config and
  the card untouched, a notice on the screen (host: `PICO_AMIGA_SAFE_BOOT=1`).

## Scanlines, the audio output stage, warp

- Video > Picture > Scanlines (Config::scanlines -> video.h `video_scanlines`, live):
  the second output line of a framebuffer row to 3/4 or 1/2 (`video_dim`, per
  nibble), never on an AMIGA_ROW_LACE4 row (both lines are fields). HSTX makes it
  from the first line's buffer (cheaper than expanding again); PIO HDMI builds the
  line with `tl_active(.., dim)` instead of copying the first one's numbers - the
  dim is applied where an entry is encoded, so core 1 builds every picture line
  (twice the line building of PICO_DV while it is on: watch PERF's `enc`); VGA dims
  before its dither tables. The PC host shows it too. Unmeasured on the board.
- Video > Picture > CRT filter (Config::crt_filter 0..6 -> `video_set_crt`,
  video_crt.h; live, with Scanlines it reads as a dot mask): pico-speccy's, made
  by MURR for lines of any format (FRANK_VIDEO_MASK=1). Two parts. The colours:
  a gamma a channel, a phosphor matrix and a lifted black as three tables of 16
  words summed a colour (`frank_video_set_colour_mix`; 48 words, no 4096-entry
  map). The mask: `frank_line_t.mask`, how dark the output columns 1..3 of each
  four are, in the steps a 4-bit channel has (7/8, 3/4, 1/2) - levels 1..3 a
  four-column profile, 4..6 a two-column grille. Order: mix, Scanlines' dim,
  mask. Where the work is done: HSTX builds such a line a pixel at a time
  without the DMA doubling (`crt_line`), so everything is a table: crt_map (the
  mix, and a second one with the dimming in), crt_pal (a palette by column,
  kept while the palette stays; a set for the dimmed lines). The first version
  did the sums a pixel and lost the picture on m2p2 at 252 MHz (a 720-pixel
  line is 8600 cycles; the system ran on, no log). Counted under QEMU as
  m68kbench does (ARM instructions a 720-pixel line): plain x2 with DMA
  doubling 1.1k, masked RGB444 x2 4.3k, masked PAL8 x1 3.4k (a plain PAL8 x1
  line is about that too). PIO HDMI encodes a slot's two columns as a pair,
  keyed by the slot's phase (`tl_m_*`: about two entries a colour); VGA masks
  before its pin tables. SRAM: 2.9 KB on the PIO boards (heap 8.1..8.4 KB,
  2026-12-17), 26 KB on m2p2 (heap 16.7 KB). The PC host does the same sums.
  The LUT's and HSTX's line code are host-tested (MURR's tests, a model of
  crt_line); the PIO and VGA paths are not timed and not seen on a board.
- Audio > Filter / Stereo separation / Drive sound (Config::audio_filter,
  stereo_sep, drive_sound -> amiga_set_audio_filter / _stereo_sep /
  _drive_sound, settings_apply_sound): the core's output stage in paula.c, integer
  (Q14) at 31300 Hz; the LED filter follows CIA-A PRA bit 1 (cia_led). Auto =
  the A500's (RC 4.4 kHz + LED) on OCS/ECS, the A1200's (LED only) on AGA. The
  drives' noise is synthesized in floppy.c (no samples): the floppy's steps and
  motor, the hard disk's heads (ide.c, a block on another cylinder). The CD is silent. The bench has `--filter
  --sep --drive-sound --floppy-speed`.
- Devices > Floppy drives > Speed (Config::floppy_speed, amiga_set_floppy_speed:
  1/2/4/8, the old FLOPPY_TURBO 4 is the default) and Warp while loading
  (Config::warp_load); Options > Warp and Win+F2 (Config::warp, never saved).
- The label (`ui_osd_label`, UiStats.cpp): Win+F2, Win+J, Win+M and the quick slots
  (Alt+Win+F3 / F4) say what they did in one line at the top centre for 1.5 s, over
  the running Amiga (uiToast stops it). Its pixels follow the band's in the same
  PSRAM buffer (none on a 2 MB chip: no label) and its rows share the drive icon's
  overlay range - the core has two.
  main.c's warp: no wait for the grid, amiga_set_audio_mute, a picture drawn only
  when video_frames() moved. Warp while loading needs a disk DMA within 25 Amiga
  frames and the motor on - the motor alone kept IK+'s demo in warp (it leaves it
  on). Host: IK+ loads at ~600-650 emulated fps.

## Built-in ROMs, machines and drives

- Built-in ROMs (Machine: DiagROM > 68000 / 68EC020 (Config::diag_cpu: the A500 with
  the A1200's CPU; the radio's second value is the ROM's index + 50); A500 > KS 1.2/1.3/2.04/2.05/3.1; A500+ > KS
  2.04/2.05/3.1; A600 > KS 2.05/3.1; A1200 > Kickstart KS 3.1/3.0 (ks31a12, ks30a12: a 68EC020,
  2 MB chip, Gayle $D1, AGA; Config::machine 3, `--a1200 --aga` on the bench; A1200 >
  Chip bus = amiga_set_chip_bus, Config::chip_bus: Stock, Stock with the cache for
  music (3, amiga_set_chip_bus_auto), With cache, Off);
  Custom ROM = a file from the card, Config::kick_file,
  Config::machine = 1: ECS, 1 MB chip RAM over the slow RAM's PSRAM, 2: the same plus
  Gayle (machine.h MACHINE_*), Machine > A600 chip RAM 1 or 2 MB (an A601, Config::a600_chip;
  with 8 MB of PSRAM - every board has it - the chip RAM area is 2 MB and the ROM buffers,
  the Win+F8 band, the MFM track and the DMS area sit 1 MB higher, main.c), `amiga_set_machine()`;
  the bench: `--a500plus`, `--a600`, `--a601` (2 MB chip);
  the menu's SET_KICK value is the ROM index + 200 x Config::machine) are linked
  into the firmware and the host with `.incbin` from `ROMS_DIR` (default `debug/`,
  git-ignored: the Kickstarts are Commodore's and must never be committed).
  `cmake/roms.cmake` lists them; an id there is what storage.nvs keeps, never
  reuse one. The firmware targets 16 MB flash; the core reads the ROM in place
  (XIP). `machine.cpp` owns ROM selection and the drives: DF0..DF3 (Devices > Floppy drives >
  Drives, Auto = one per disk of an `.m3u` set, or its `#DRIVES:n` line - ours:
  Gobliiins reads DF0 only and hangs short of memory with 3; Kickstart finds DF1+ by drive ID
  at reset). An ADF streams from the card; a `.dms` is unpacked at insert time by
  `src/pico/dms.c` (xDMS port, its ~100 KB work area in PSRAM) into a per-drive
  880 KB PSRAM slot above 2 MB, write-protected. The bench takes `--adf x.dms` too,
  up to 8 `--adf` (DF0..DF3, the rest for `--swap`), `--drives N` and `--write-back`
  (written disks saved to their files). Devices > Floppy drives > New blank disk formats an empty
  OFS ADF on the card (`machine_new_disk`); with an .m3u set loaded it is appended
  to the set (games' own save-disk formatters: swap it in with Ctrl+F12).

## Snapshots

- Snapshots (pico-speccy's `.pss` as `.pas`): `src/amiga/state.c` saves and
  loads the core between frames as blocks (`amiga_state_save/load`); each module's
  `*_state(st_t*)` moves its fields both ways (ST_SIZE / ST_SAVE / ST_LOAD), fixes
  up what derives from them under ST_LOAD, and takes a new field at its END (older
  snapshots read it as 0). MACH comes first (model, ROM CRCs) and is checked before
  anything changes. `src/pico/snapshot.cpp` is the file: "PAS1" header, NAME
  (renamed in place), CFG (model, Kickstart, the drives' disks with size and date),
  then the core's blocks; the disks' contents are not in it. Snapshots > Load from
  file / Quick slots (40, `/pico-amiga/snapshots/persistN.pas`, `ui/UiSnap.cpp`);
  Win+F3 / Win+F4 open the slots (Enter loads / saves), Alt+Win+F3 / Alt+Win+F4
  load / save `Config::persist_slot` at once; a `.pas` opens from Win+F5 (no F2
  key). The bench: `--state-save N:file` / `--state-load file` (the core's blocks
  only); smoke checks a round trip mid-boot.

## LHA archives and WHDLoad

- An `.lha` / `.lzh` opened on the A600 / A1200 (Win+F5, or Devices > Hard disk >
  Master > Mount... > Image file) boots as the IDE master (`machine_boot_lha`): `src/pico/lha.c`
  unpacks it (lh0, lh4-lh7, header levels 0-2), `ffs.c` writes a bare DOS\1
  partition (ide.c's virtual RDB goes in front), `whdboot.c` decides what goes on
  it - the archive, `C/WHDLoad`, the Kickstart images the slave names (a
  case-insensitive search of the slave for "40068.A1200" etc.; UFO CD32 lists three)
  from the built-in ROMs under their WHDLoad names (`builtin_rom_t.file`) with
  their `.RTB`, the files of the card's `/pico-amiga/whdload/` (first wins), and
  `S/Startup-Sequence`: `CD` into the slave's folder, `C:WHDLoad SLAVE=x PRELOAD`
  plus the icon's tooltypes (the icon whose `SLAVE=` names a slave; WHDLoad's own
  local options only, `$hex` made decimal as its CLI wants, MMU / Snoop / Chk left
  out). No slave: the first hunk file near the top runs instead; an archive with
  its own `S/Startup-Sequence` keeps it. A bare executable (Win+F5: any file that
  starts with $000003F3, `machine_is_program`) gets a volume of its own the same way
  (`whd_job_t.run`, no archive). Every volume has empty C, S, L, Libs, Devs, Fonts:
  the boot assigns only folders that exist, and a missing LIBS: asks for a volume.
- The image is `/pico-amiga/whdload/images/<name>.hdf`, built once (the DMS area is the
  arena: the floppies are ejected - DF0 would boot first - and the build runs on
  an 8 KB heap stack, pico-speccy's zipCallOnStack) and stamped at byte 16 of block 0
  with the archive's size and date: an unchanged archive boots its image again
  with the saves in it. 2 MB are left free for them.
- WHDLoad's files are linked from `ROMS_DIR/WHDLoad/` (cmake/roms.cmake: every file
  there, its path there its path on the volume); none: the card folder must have
  `C/WHDLoad`. WHDLoad 20.1 runs slaves on the 68000 with KS 2.05 / 3.1.
- Machine > A600 / A1200 > Fast RAM (Config::fast_ram: 0, 1, 2, 4 MB): a Zorro II
  board from the end of the DMS area (machine_fast_max keeps the builder's arena;
  drives whose DMS slot it takes are ejected). WHDLoad's ExpMem ("other memory")
  needs it: UFO CD32 asks for 1.5 MB ("Can't allocate ExpMem" without).
  Its description says it is for WHDLoad and games that need the memory: on
  this board demos run better without it (a 68EC020 in fast RAM runs twice the
  instructions, the demo fills them, and the board pays in PSRAM misses).
  With a board on, main.c slows code in fast RAM down while frames run late
  from the emulation (amiga_set_fast_throttle; not a setting, always on); the
  PERF line's `thr a-b` is its range that second.
- Checked: HeroQuest (A600 KS 2.05 / 3.1, A1200), UFO Enemy Unknown CD32 (A1200 + 4 MB);
  install-only archives (HATE.lha: the installer and slave, no data) stop in
  WHDLoad with "object not found", as on a real Amiga.
- Devices > Hard disk (A600 / A1200): Master and Slave (`machine_set_hdf(unit, ..)`,
  Config::hdf / hdf_raw and hdf2 / hdf2_raw). Mount... is one list, pico-speccy's
  rawSourcePick: "Image file (HDF, LHA)..." then the card's partitions (the one in
  use under the cursor; no partition table: straight to the browser). An LHA goes
  to the master only (it is the boot drive; the slave holding that image lets go
  of it); one file or one writable window never sits in both drives.
- The card's folder is `/pico-amiga` (pico-speccy's layout: snapshots/, whdload/,
  disks/ in it); it was `/amiga`, which machine_home_migrate renames once at boot,
  Config's paths following.
- The CD32 (Config::machine 4, Machine > CD32: `ks31cd32` with `cd32ext` mapped at
  $E00000 - roms.cmake's machine "-" lists a ROM under no row; a Custom ROM takes
  ext.rom from its folder). Devices > CD drive (Config::cd, `machine_set_cd`): an
  `.iso` or `.cue` (BROWSE_CD); Win+F5 on one switches the machine to the CD32
  first (insertCd). The CD32 has no floppy port: `drives_wanted()` is 0 there
  (amiga_set_drives(0): every drive line high, the disk left in DF0 not read and
  back with the next machine), Devices > Floppy drives is hidden, an ADF opened
  with Win+F5 gets a toast. The disc's TOC and one open track file are on the heap while
  it is in. The NVRAM (1 KB on the heap while the machine is a CD32) goes to
  /pico-amiga/cd32.nvram a second after the Amiga last wrote it (machine_frame).
  The pad: see the pad's map below. Win+F8's
  disk line and the drive icon show the CD as they do the hard disk (UiStats
  diskStatus).
- The pad's map (joymap.h, input.cpp, ui/UiJoy.cpp; pico-speccy's joydef without its
  joystick types and profiles): Config::joydef[14] gives each control of the pad
  (pico-speccy's slots: the drivers push the directions, A, B, Start, Select as
  VK_DPAD_*, the rest - X, Y, Z = L, C = R, L2, R2 - as VK_JOY_*; a SNES pad's four
  extra buttons too, input_devices.cpp) an action JOY_A_*: a direction, one of the
  CD32 pad's seven buttons, or none. Config::joykey[12] gives each action a key
  (a VK of frank/vkeys.h, letters as lower case), used while Keyboard as joystick is on
  (Config::CursorAsJoy, Win+J; Ctrl+J before, which reached the Amiga too): such a key no longer reaches the Amiga. input_frame
  ORs both into amiga_joystick (red = fire) and amiga_cd32_pad; off a CD32 blue is
  the second fire button (POTGOR DATRY). Both in storage.nvs as "joydef" /
  "joykeys" lists ("joykeys" since the VKs became MURR's, 2026-12: an old "joykey"
  list is ignored and the defaults come back). Devices > Input > Pad buttons /
  Keyboard keys are pico-speccy's
  spatial page (cells where the controls are, the cursor moving to the nearest
  cell that way, Test lighting what is held); a key is assigned by pressing it.
