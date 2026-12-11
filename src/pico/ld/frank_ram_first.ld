/* PICO-AMIGA: frank-sdk's linker script takes this in at ORIGIN(RAM), before
 * .ram_vector_table (CMakeLists: frank_linker_fragments).  The PIO HDMI's entry
 * window (video_pio.c, tmds_lut.h) must sit inside one 64 KB-aligned block: its
 * PIO address converter builds window_base | entry << 4 with the base from the X
 * register's 16 bits.  It goes first, at 0x20000000, where that costs nothing;
 * NOLOAD and outside crt0's .bss range, video_pio.c fills it.  The vector table
 * after it needs its own 512-byte alignment (VTOR), which it had for free at
 * ORIGIN(RAM) (pico-speccy's rp2350-memmap.ld does the same).  On an HSTX board
 * (frank-sdk's scanout, video_frank.c) the section is empty and nothing moves. */
    .hdmi_lut (NOLOAD): {
        . = ALIGN(65536);
        *(.bss.hdmi_lut_window)
        . = ALIGN(512);
    } > RAM
