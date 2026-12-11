/* PICO-AMIGA: frank-sdk's linker script takes this in after .bss, before .heap
 * (CMakeLists: frank_linker_fragments).  Musashi's hot handler sets - the
 * 68000's (tools/musashi_hot.txt, gen/m68kops.c) and the 68EC020's
 * (tools/musashi_hot_020.txt, gen/m68kops_020.c) - are two sections at ONE SRAM
 * address, as ld's OVERLAY command lays them out: their load images sit in
 * flash after .data's, crt0 does not copy them (it copies __data_start__ to
 * __data_end__ and zeroes __bss_start__ to __bss_end__ only, and the window is
 * outside both), board_load_cpu_overlay() copies the running CPU's set in at
 * amiga_set_cpu().  Only one CPU runs at a time, so the window costs the larger
 * set, not the sum (m68kconf.h M68KI_HOT_SECTION, CMake AMIGA_OVL). */
    m68k_ovl_000 : {
        . = ALIGN(4);
        __m68k_ovl_start = .;
        *(m68k_ovl_000*)
        . = ALIGN(4);
    } > RAM AT> FLASH
    m68k_ovl_020 ADDR(m68k_ovl_000) : {
        *(m68k_ovl_020*)
        . = ALIGN(4);
    } > RAM AT> FLASH
    /* The region's counter stands at the end of the LAST section, the smaller
     * set's: this 4-byte section at the window's end moves it there, so the
     * SDK's .heap (__end__ = .) starts after the larger set. */
    .m68k_ovl_end ADDR(m68k_ovl_000) + MAX(SIZEOF(m68k_ovl_000), SIZEOF(m68k_ovl_020)) (NOLOAD) : {
        . = ALIGN(4);
        . += 4;
        __m68k_ovl_end = .;
    } > RAM
    __load_start_m68k_ovl_000 = LOADADDR(m68k_ovl_000);
    __load_stop_m68k_ovl_000  = LOADADDR(m68k_ovl_000) + SIZEOF(m68k_ovl_000);
    __load_start_m68k_ovl_020 = LOADADDR(m68k_ovl_020);
    __load_stop_m68k_ovl_020  = LOADADDR(m68k_ovl_020) + SIZEOF(m68k_ovl_020);
