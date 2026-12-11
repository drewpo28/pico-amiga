/* PICO-AMIGA: frank-sdk's linker script takes this in at ORIGIN(RAM), before
 * .ram_vector_table (CMakeLists: frank_linker_fragments).  The PIO HDMI's entry
 * window (frank-sdk's LUT back-end, drivers/video/pio/hdmi_lut.c, or video_pio.c
 * with tmds_lut.h in the A/B build) must sit inside one 64 KB-aligned block: its
 * PIO address converter builds window_base | entry << 4 with the base from the X
 * register's 16 bits.  It goes first, at 0x20000000, where that costs nothing;
 * NOLOAD and outside crt0's .bss range, the scanout fills it.  The vector table
 * after it needs its own 512-byte alignment (VTOR), which it had for free at
 * ORIGIN(RAM) (pico-speccy's rp2350-memmap.ld does the same).  On an HSTX board
 * (frank-sdk's HSTX scanout, video_frank.c) both sections are empty and nothing
 * moves. */
    .hdmi_lut (NOLOAD): {
        . = ALIGN(65536);
        KEEP(*(.bss.frank_video_lut))
        *(.bss.hdmi_lut_window)
        . = ALIGN(512);
    } > RAM
