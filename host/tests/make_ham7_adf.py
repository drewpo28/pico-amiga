#!/usr/bin/env python3
"""Build a bootable OCS test ADF for HAM7 (BPU = 7 in lowres, issue #3): Agnus
fetches four planes, Denise shows six - planes 5 and 6 are BPL5DAT / BPL6DAT as
last written.  The copper list points all six plane pointers at a buffer of 1s,
sets BPLCON0 = $7A00 (BPU 7, HAM, COLOR), COLOR00 = black, COLOR15 = $F00, and
writes BPL5DAT = $7777, BPL6DAT = $CCCC every frame.

Right: planes 1-4 are 1s (the data $F) and planes 6 / 5 give, every four pixels,
"modify red, green, blue, blue": white ($FFF) inside, the black border around.
Six planes fetched (planes 5, 6 from the 1s) would be "modify green" only:
$0F0.  The data registers dropped, the value 15: COLOR15, $F00.  smoke.sh
checks it.

On line $A0 the copper writes BPLCON1 (unchanged) in the middle of the
window: the line is drawn in two ranges, and the second, which ends in the
right border, must carry the HAM colour on (it began again from black once:
the render thread's steps split every line so)."""
import struct, sys

code = bytearray()
labels, fixups = {}, []

def w(*words):
    for x in words: code.extend(struct.pack(">H", x & 0xFFFF))
def l(x): w(x >> 16, x)
def label(n): labels[n] = len(code)
def br(op, n):
    fixups.append(("s", len(code), n)); w(op << 8)
def dbf_d1(n):
    w(0x51C9); fixups.append(("w", len(code), n)); w(0)
def move_w_abs(imm, a): w(0x33FC, imm); l(a)
def move_l_abs(imm, a): w(0x23FC); l(imm); l(a)
def lea_a0(a): w(0x41F9); l(a)
def fill_w(a, words, v):
    lea_a0(a); w(0x323C, words - 1)
    n = "f%d" % len(code); label(n); w(0x30FC, v); dbf_d1(n)
def cop(*moves):
    for x in moves: w(0x20FC); l(x)

move_w_abs(0x7FFF, 0xDFF09A)           # INTENA: all off
move_w_abs(0x7FFF, 0xDFF096)           # DMACON: all off
fill_w(0x60000, 0x3000, 0xFFFF)        # 24 KB of 1s: every plane's
lea_a0(0x50000)
for p in range(6):                     # BPL1PT..BPL6PT = $60000
    cop(((0xE0 + 4 * p) << 16) | 0x0006, ((0xE2 + 4 * p) << 16) | 0x0000)
cop(0x01007A00,                        # BPLCON0: BPU 7 (lowres), HAM, COLOR
    0x01020000, 0x01040000, 0x01080000, 0x010A0000,
    0x008E2C81, 0x00902CC1,            # DIW 320 x 256
    0x00920038, 0x009400D0,            # DDF lowres
    0x01800000, 0x019E0F00,            # COLOR00 = black, COLOR15 = $F00
    0x01187777, 0x011ACCCC,            # BPL5DAT, BPL6DAT
    0xA071FFFE, 0x01020000,            # line $A0, mid-window: BPLCON1 = 0 (no change)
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
open(sys.argv[1] if len(sys.argv) > 1 else "ham7-test.adf", "wb").write(adf)
