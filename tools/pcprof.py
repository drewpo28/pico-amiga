#!/usr/bin/env python3
"""Sum the PC profiler's dumps (Debug > PC profiler: MURR's frank_prof_*) from a
UART log and name the hot code from the firmware's ELF.

  tools/pcprof.py LOG ELF [--core 0|1] [--cpu 000|020] [--mode off|x2|x2+8|x3|x3+8] [--from N] [--to N] [--top N]

The firmware samples one core at a time (perf_log.c, core 0 and core 1 in turn):
each run prints "PROF core N", then MURR's "PROF BEGIN <n>", <n> sampled PCs as
lines of eight hex words, and "PROF END".  --core picks the runs of one core
(default 0; core 1 is the scanout and Denise's stages).  This sums the PCs by
function (addr2line -f) and by 64-byte bucket, with where the code runs from
(SRAM / flash).  --cpu names the handler overlay's code by that CPU's set
(default: the 68EC020's when the log's boot line is an A1200's or a CD32's).
--mode keeps the runs after a PERF line with that A1200 load test; --from / --to
pick runs by the number of the PERF line before them (1-based)."""
import re, subprocess, sys
from collections import defaultdict

def addr2line():
    for p in ("/home/drew/.pico-sdk/toolchain/15_2_Rel1/bin/arm-none-eabi-addr2line",
              "arm-none-eabi-addr2line"):
        try:
            subprocess.run([p, "--version"], capture_output=True, check=True)
            return p
        except (OSError, subprocess.CalledProcessError):
            pass
    sys.exit("no arm-none-eabi-addr2line")

def mode_of(line):
    m = re.search(r"LOAD TEST cpu (x\d)( \+ 8 planes)?", line)
    return "off" if not m else m.group(1) + ("+8" if m.group(2) else "")

def region(a):
    if 0x10000000 <= a < 0x11000000: return "flash"
    if 0x20000000 <= a < 0x20082000: return "SRAM"
    return "?"

def main():
    args = sys.argv[1:]
    if len(args) < 2: sys.exit(__doc__)
    log, elf = args[0], args[1]
    opt = lambda k, d=None: args[args.index(k) + 1] if k in args else d
    want, lo, hi, top = opt("--mode"), int(opt("--from", 1)), int(opt("--to", 10**9)), int(opt("--top", 30))
    core = int(opt("--core", "0"))
    pcs = defaultdict(int)
    total = runs = dropped = 0
    perf_n, mode, run_core, inside, keep = 0, "off", None, False, False
    for raw in open(log, errors="replace"):
        line = raw.rstrip("\r\n")
        if "PERF fps" in line:
            perf_n += 1
            mode = mode_of(line)
            continue
        m = re.search(r"PROF core (\d)", line)
        if m:
            run_core = int(m.group(1))
            continue
        if re.search(r"PROF BEGIN \d+", line):
            inside = True
            keep = run_core == core and lo <= perf_n <= hi and (not want or mode == want)
            if keep: runs += 1
            continue
        if "PROF END" in line:
            inside, run_core = False, None
            continue
        if not (inside and keep): continue
        words = line.split()
        # A line mangled by interleaved UART output (not eight words, a word not
        # hex, an address outside flash / SRAM) is dropped whole.
        if len(words) != 8 or not all(re.fullmatch(r"[0-9a-fA-F]{8}", w) for w in words):
            dropped += 1
            continue
        vals = [int(w, 16) for w in words]
        if any(v and region(v) == "?" for v in vals):
            dropped += 1
            continue
        for v in vals:
            if v:                    # 0: a slot the run did not fill
                pcs[v & ~1] += 1
                total += 1
    if not total: sys.exit(f"no PROF samples of core {core} (Debug > PC profiler on, UART log on?)")
    addrs = sorted(pcs)
    a2l = subprocess.run([addr2line(), "-f", "-e", elf] + [hex(a) for a in addrs],
                         capture_output=True, text=True).stdout.split("\n")
    names = {a: a2l[2 * i] for i, a in enumerate(addrs)}
    # Musashi's two handler sets share one SRAM window (the overlay), so an
    # address there has two names: take the running CPU's set.
    cpu = opt("--cpu") or ("020" if re.search(r"^(A1200|CD32) \(", open(log, errors="replace").read(), re.M) else "000")
    syms = []
    out = subprocess.run([addr2line().replace("addr2line", "objdump"), "-t", "-j", "m68k_ovl_" + cpu, elf],
                         capture_output=True, text=True).stdout
    for l in out.split("\n"):
        f = l.split()
        if len(f) >= 5 and f[-3] == "m68k_ovl_" + cpu and not f[-1].startswith("$") and int(f[-2], 16):
            syms.append((int(f[0], 16) & ~1, int(f[-2], 16), f[-1]))
    for a in addrs:
        for s, n, name in syms:
            if s <= a < s + n:
                names[a] = name
                break
    funcs, buckets, bnames = defaultdict(int), defaultdict(int), {}
    for a, n in pcs.items():
        funcs[(names[a], region(a))] += n
        b = a & ~63
        buckets[b] += n
        bnames.setdefault(b, names[a])
    print(f"core {core}: {total} samples in {runs} runs" + (f", {dropped} mangled lines dropped" if dropped else ""))
    print("\nby function:")
    for (f, r), n in sorted(funcs.items(), key=lambda x: -x[1])[:top]:
        print(f"  {100 * n / total:5.1f}%  {r:5}  {f}")
    print("\nby 64-byte bucket:")
    for b, n in sorted(buckets.items(), key=lambda x: -x[1])[:top]:
        print(f"  {100 * n / total:5.1f}%  {b:08X} {region(b):5}  {bnames[b]}")

main()
