# FatFs as pico-amiga configures MURR's (external/murr/drivers/storage/fatfs,
# ffconf.h's #ifndef options): CP1251 names in ANSI strings (the menu's font),
# "SD:" and "USB:" as volume names, no 512-byte buffer in a FIL (FF_FS_TINY 1: partial
# sectors go through the volume's window; 0 cost 3.5 KB of SRAM in the drives' FILs),
# no file locks, f_expand and the volume label, no mkfs: what external/fatfs had. The firmware and the host
# (host_fatfs.cpp, FatFs's types over a folder) both build with these.
set(AMIGA_FATFS_DEFS
    FF_CODE_PAGE=1251 FF_LFN_UNICODE=0 FF_FS_RPATH=1 FF_STR_VOLUME_ID=1
    FF_FS_TINY=1 FF_FS_LOCK=0 FF_USE_EXPAND=1 FF_USE_LABEL=1 FF_USE_MKFS=0)
set(AMIGA_FATFS_DIR ${CMAKE_CURRENT_LIST_DIR}/../external/murr/drivers/storage/fatfs)
