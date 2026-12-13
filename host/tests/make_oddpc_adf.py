#!/usr/bin/env python3
"""Build a bootable test ADF for a branch to an odd address on the 68000: the
bootblock enters supervisor mode, points the address error vector ($0C) at a
handler and the trace vector at a counter, and runs BRA.W with an odd
displacement twice - plainly, then with SR's T1 set.  Each time the 68000 faults
inside the branch: an address error with no trace exception, its 7-word frame
holding the BRA's opcode, the odd target as the access address and the BRA's
address + 2 as the PC (Super Cars' loader relies on all of it, issue #1).  The
handler counts the frames that are right; it prints "ODDPC " and the two counts
as letters ('A' + n) on the serial port: "ODDPC CA" (two good frames, no trace)."""
import struct, sys

def asm(items):
    """items: bytes, label names (str) and ("rel", label, at) displacement
    words, PC-relative to the word itself."""
    out, labels, fix = bytearray(), {}, []
    for it in items:
        if isinstance(it, str):
            labels[it] = len(out)
        elif isinstance(it, tuple):
            fix.append((len(out), it[1]))
            out += b"\0\0"
        else:
            out += it
    for at, lab in fix:
        struct.pack_into(">h", out, at, labels[lab] - at)
    return out, labels

h = bytes.fromhex
sup, _ = asm([
    h("2F38000C"),                 # move.l $0C.w,-(sp)
    h("2F380024"),                 # move.l $24.w,-(sp)
    h("41FA"), ("rel", "aerr"),    # lea    aerr(pc),a0
    h("21C8000C"),                 # move.l a0,$0C.w
    h("41FA"), ("rel", "trc"),     # lea    trc(pc),a0
    h("21C80024"),                 # move.l a0,$24.w
    h("7E00 7C00".replace(" ", "")),  # moveq #0,d7 ; moveq #0,d6
    h("284F"),                     # movea.l sp,a4
    h("47FA"), ("rel", "bra1"),    # lea    bra1(pc),a3
    h("4BFA"), ("rel", "back1"),   # lea    back1(pc),a5
    "bra1", h("60000011"),         # bra.w  *+$13         ; odd
    "back1",
    h("47FA"), ("rel", "bra2"),    # lea    bra2(pc),a3
    h("4BFA"), ("rel", "back2"),   # lea    back2(pc),a5
    h("007C8000"),                 # ori.w  #$8000,sr     ; T1
    "bra2", h("60000011"),         # bra.w  *+$13         ; odd, traced
    "back2",
    h("21DF0024"),                 # move.l (sp)+,$24.w
    h("21DF000C"),                 # move.l (sp)+,$0C.w
    h("4E73"),                     # rte
    "aerr",                        # frame: fc.w addr.l ir.w sr.w pc.l
    h("0C6F60000006"),             # cmpi.w #$6000,6(sp)
    h("6616"),                     # bne.s  out
    h("41EB0002"),                 # lea    2(a3),a0
    h("B1EF000A"),                 # cmpa.l 10(sp),a0
    h("660C"),                     # bne.s  out
    h("41EB0013"),                 # lea    $13(a3),a0
    h("B1EF0002"),                 # cmpa.l 2(sp),a0
    h("6602"),                     # bne.s  out
    h("5286"),                     # addq.l #1,d6
    "out",
    h("2E4C"),                     # movea.l a4,sp
    h("4ED5"),                     # jmp    (a5)
    "trc", h("52874E73"),          # addq.l #1,d7 ; rte
])

msg = b"ODDPC \0\0"
main, _ = asm([
    h("4BFA"), ("rel", "sup"),     # lea     sup(pc),a5
    h("4EAEFFE2"),                 # jsr     -30(a6)      ; exec Supervisor()
    h("41FA"), ("rel", "msg"),     # lea     msg(pc),a0
    "loop", h("7000"),             # moveq   #0,d0
    h("1018"),                     # move.b  (a0)+,d0
    h("6706"),                     # beq.s   counts
    h("6100"), ("rel", "put"),     # bsr.w   put
    h("60F4"),                     # bra.s   loop
    "counts", h("7041D086"),       # moveq   #'A',d0 ; add.l d6,d0
    h("6100"), ("rel", "put"),     # bsr.w   put
    h("7041D087"),                 # moveq   #'A',d0 ; add.l d7,d0
    h("6100"), ("rel", "put"),     # bsr.w   put
    "hang", h("60FE"),             # bra.s   hang
    "put", h("00400100"),          # ori.w   #$100,d0     ; stop bit
    h("33C000DFF030"),             # move.w  d0,$dff030   ; SERDAT
    h("323C1000"),                 # move.w  #$1000,d1
    h("51C9FFFE"),                 # dbf     d1,*
    h("4E75"),                     # rts
    "sup", sup, "msg", msg,
])
assert main.index(h("6706")) + 2 + 6 == main.index(h("7041D086"))

boot = bytearray(1024)
boot[0:4] = b"DOS\0"
struct.pack_into(">I", boot, 8, 880)
boot[12:12 + len(main)] = main
s = 0
for i in range(0, 1024, 4):
    s += struct.unpack_from(">I", boot, i)[0]
    if s > 0xFFFFFFFF:
        s = (s + 1) & 0xFFFFFFFF
struct.pack_into(">I", boot, 4, (~s) & 0xFFFFFFFF)

adf = bytearray(901120)
adf[0:1024] = boot
open(sys.argv[1] if len(sys.argv) > 1 else "oddpc-test.adf", "wb").write(adf)
