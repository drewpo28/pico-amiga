#!/usr/bin/env python3
"""Build a bootable AGA test ADF for BSCAN2 (FMODE bit 14, scan doubling): every
plane takes BPL1MOD on one line and BPL2MOD on the next, by the line's parity
against DIWSTRT's (WinUAE bitplane_rga_ptmod).  Depth's Desire shows its 4-plane
pictures so, with BPL1MOD = -40 and BPL2MOD = 0.

One lowres plane, its buffer's lines alternately 1s and 0s; COLOR00 black,
COLOR01 white; FMODE = $4000, BPL1MOD = -40, BPL2MOD = 0.  Right: each buffer
line twice - two white lines, two black, from the window's first line on
(4 output rows each in the bench's screenshot).  Without BSCAN2 plane 1 (odd)
keeps BPL1MOD and repeats the buffer's first line: all white.  smoke.sh checks
it."""
import struct, sys

code = bytearray()
labels, fixups = {}, []

def w(*words):
    for x in words: code.extend(struct.pack(">H", x & 0xFFFF))
def l(x): w(x >> 16, x)
def label(n): labels[n] = len(code)
def br(op, n):
    fixups.append(("s", len(code), n)); w(op << 8)
def dbf(dn, n):
    w(0x51C8 | dn); fixups.append(("w", len(code), n)); w(0)
def move_w_abs(imm, a): w(0x33FC, imm); l(a)
def move_l_abs(imm, a): w(0x23FC); l(imm); l(a)
def lea_a0(a): w(0x41F9); l(a)
def fill_w(a, words, v):
    lea_a0(a); w(0x323C, words - 1)
    n = "f%d" % len(code); label(n); w(0x30FC, v); dbf(1, n)
def cop(*moves):
    for x in moves: w(0x20FC); l(x)

move_w_abs(0x7FFF, 0xDFF09A)           # INTENA: all off
move_w_abs(0x7FFF, 0xDFF096)           # DMACON: all off
fill_w(0x60000, 256 * 20, 0xFFFF)      # 256 lines of 40 bytes, all 1s
lea_a0(0x60028)                        # then every other line (1, 3, ...) 0s
w(0x343C, 127)                         # move.w #127,d2
label("line"); w(0x323C, 19)           # move.w #19,d1
label("word"); w(0x4258)               # clr.w (a0)+
dbf(1, "word")
w(0xD0FC, 40)                          # adda.w #40,a0: skip the 1s line
dbf(2, "line")
lea_a0(0x50000)
cop(0x00E00006, 0x00E20000,            # BPL1PT = $60000
    0x01001200,                        # BPLCON0: 1 plane, COLOR
    0x01020000, 0x01040000,
    0x0108FFD8, 0x010A0000,            # BPL1MOD = -40, BPL2MOD = 0
    0x01FC4000,                        # FMODE: BSCAN2, 16-bit fetch
    0x008E2C81, 0x00902CC1,            # DIW 320 x 256
    0x00920038, 0x009400D0,            # DDF lowres
    0x01800000, 0x01820FFF,            # COLOR00 black, COLOR01 white
    0xFFFFFFFE)
move_l_abs(0x50000, 0xDFF080)          # COP1LC
w(0x33C0); l(0xDFF088)                 # COPJMP1
move_w_abs(0x8380, 0xDFF096)           # DMACON: SET | DMAEN | BPLEN | COPEN
label("forever"); br(0x60, "forever")

for kind, at, n in fixups:
    d = labels[n] - (at + 2) if kind == "s" else labels[n] - at
    if kind == "s":
        assert -128 <= d < 128 and d != 0, (n, d)
        code[at + 1] = d & 0xFF
    else:
        struct.pack_into(">h", code, at, d)

boot = bytearray(1024)
boot[0:4] = b"DOS\0"
struct.pack_into(">I", boot, 8, 880)
assert 12 + len(code) <= 1024
boot[12:12 + len(code)] = code
s = 0
for i in range(0, 1024, 4):
    s += struct.unpack_from(">I", boot, i)[0]
    if s > 0xFFFFFFFF:
        s = (s + 1) & 0xFFFFFFFF
struct.pack_into(">I", boot, 4, (~s) & 0xFFFFFFFF)

adf = bytearray(901120)
adf[0:1024] = boot
open(sys.argv[1] if len(sys.argv) > 1 else "bscan2-test.adf", "wb").write(adf)
