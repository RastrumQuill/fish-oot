#!/usr/bin/env python3
"""The exactness check over the whole game: do two builds hand the RSP the same graphics, make the same sound, answer
every collision question alike and keep every actor in the same state, frame by frame, in every scene?

  exact_check.py run ROM ELF OUT [--parts 8] [--jobs 3] [--variant s0]
      plays an exact_scenes ROM (fishmod/scripts/exact_scenes.inc.c) in ares, the scenes dealt into PARTS runs, and
      keeps each part's logs (OUT/part<k>/{gfx,col,aud,state}.bin). Needs an X display and gdb-multiarch.
  exact_check.py stop ROM_A ELF_A ROM_B ELF_B OUT PART FRAME
      plays both to that frame and prints what differs in its display lists.
  exact_check.py compare OUT_A OUT_B
      compares them frame by frame. Says SAME, or the first frame of each log that differs and its scene.
      Exit code 1 when anything differs or a part didn't reach its end.
"""
import argparse, concurrent.futures as cf, json, os, re, struct, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
ARES = os.environ.get("ARES", "/opt/src/ares/build/rundir/bin/ares")
PORT = 9223  # (not ares_run.sh's or the audio sweep's: both can run beside this)
# name: pointer symbol, count symbol, words a record
LOGS = {"gfx": ("gFishmodGfxLog", "gFishmodGfxLogCount", 9), "col": ("gFishmodColLog", "gFishmodColLogFrames", 8),
        "aud": ("gFishmodAudLog", "gFishmodAudLogCount", 4), "state": ("gFishmodStateLog", "gFishmodStateLogCount", 4)}


def symbols(elf):
    out = subprocess.run(["mips-linux-gnu-nm", elf], capture_output=True, text=True, check=True).stdout
    return {f[2]: int(f[0], 16) for f in (l.split() for l in out.splitlines()) if len(f) == 3}


def emulate(rom, leg, slot, maxsecs, ram):
    """Plays the ROM without picture, sound or profilers until the sweep's leg reads 0xFFFE, then saves the memory."""
    port = PORT + slot
    conf = open(os.path.join(HERE, "ares_debug.bml")).read()
    conf = re.sub(r"(?m)^(\s*Port:\s*)9123", rf"\g<1>{port}", conf)
    out, section = [], ""
    for line in conf.splitlines():
        if line and not line[0].isspace():
            section = line.strip()
        if section in ("Video", "Audio"):
            line = re.sub(r"^  Driver: .*", "  Driver: None", line)
        if section == "Audio":
            line = re.sub(r"^  Blocking: .*", "  Blocking: false", line)
        out.append(line)
    cfg = tempfile.NamedTemporaryFile("w", suffix=".bml", delete=False)
    cfg.write("\n".join(out) + "\n")
    cfg.close()
    gdb = lambda *cmds: subprocess.run(
        ["gdb-multiarch", "-q", "-batch", "-ex", "set architecture mips:4000", "-ex", "set endian big", "-ex",
         f"target remote 127.0.0.1:{port}"] + [x for c in cmds for x in ("-ex", c)], capture_output=True, text=True).stdout
    log = open(ram + ".log", "w")
    p = subprocess.Popen([ARES, "--settings-file", cfg.name, "--system", "Nintendo 64", "--no-file-prompt", rom],
                         stdout=log, stderr=log, env=dict(os.environ, ARES_NORDP="1"))
    t0, ended = time.time(), False
    try:
        while not ended and time.time() - t0 < maxsecs and p.poll() is None:
            time.sleep(20)
            m = re.search(r"leg (\d+)", gdb(f'printf "leg %u\\n", *(unsigned int*){leg:#x}', "detach"))
            ended = bool(m) and int(m[1]) == 0xFFFE
        gdb(f"dump binary memory {ram} 0x80000000 0x80800000")
    finally:
        if p.poll() is not None:
            print(f"ares ended by itself: {p.returncode}", flush=True)
        p.kill()
        p.wait()
        os.remove(cfg.name)
    return ended


def lists(d, elf):
    """The stopped frame's four display lists: [(name, address, commands' bytes, allocations' bytes)]."""
    ram = open(os.path.join(d, "ram.bin"), "rb").read()
    syms = symbols(elf)
    word = lambda a: struct.unpack_from(">I", ram, a & 0x7FFFFF)[0]
    out = []
    for i, name in enumerate(("work", "polyOpa", "polyXlu", "overlay")):
        size, start, p, dd = struct.unpack_from(">4I", ram, (word(syms["gFishmodExactArenas"] + 4 * i)) & 0x7FFFFF)
        cut = lambda a, b: ram[a & 0x7FFFFF:b & 0x7FFFFF]
        out.append((name, start, cut(start, p), dd, cut(dd, start + size)))
    return out


def stop(a):
    """Plays both builds to one frame and prints the first commands and allocations that differ."""
    got = []
    for k, (rom, elf) in enumerate(((a.rom_a, a.elf_a), (a.rom_b, a.elf_b))):
        out = os.path.join(a.out, "ab"[k])
        os.makedirs(out, exist_ok=True)
        play(rom, symbols(elf), out, a.variant, a.parts, a.part, k, a.maxsecs, a.frame + 1)
        got.append(lists(os.path.join(out, f"part{a.part}"), elf))
    for (name, sa, ca, da, aa), (_, sb, cb, db, ab) in zip(*got):
        print(f"{name}: commands {len(ca)}/{len(cb)} bytes, allocations {len(aa)}/{len(ab)}")
        for what, x, y, step in (("command", ca, cb, 8), ("allocation (from the end)", aa[::-1], ab[::-1], 4)):
            shown = 0
            for i in range(0, min(len(x), len(y)), step):
                u, v = x[i:i + step], y[i:i + step]
                if u != v and shown < a.show:
                    if step == 4:
                        u, v = u[::-1], v[::-1]
                    print(f"  {what} +{i:#x}: {u.hex()} | {v.hex()}")
                    shown += 1
    return 0


def play(rom, syms, out, variant, parts, part, slot, maxsecs, stop=0):
    d = os.path.join(out, f"part{part}")
    os.makedirs(d, exist_ok=True)
    data = bytearray(open(rom, "rb").read())
    opt = int(variant[1]) | (variant[0] == "c") << 4 | parts << 8 | part << 16
    struct.pack_into(">II", data, 0x34, stop, opt)
    prom = os.path.join(d, "rom.z64")
    open(prom, "wb").write(data)
    for attempt in range(3):  # (an emulator that died before it could be read: played again)
        ended = emulate(prom, syms["gFishmodSweepLeg"], slot, maxsecs, os.path.join(d, "ram.bin"))
        if os.path.exists(os.path.join(d, "ram.bin")):
            break
        print(f"part {part}: the emulator stopped before its memory was read, try {attempt + 1}", flush=True)
    ram = open(os.path.join(d, "ram.bin"), "rb").read()
    word = lambda a: struct.unpack_from(">I", ram, a & 0x7FFFFF)[0]
    n = {}
    for name, (ptr, cnt, words) in LOGS.items():
        p, c = word(syms[ptr]), word(syms[cnt])
        n[name] = c if p else 0
        a = p & 0x7FFFFF
        open(os.path.join(d, name + ".bin"), "wb").write(ram[a:a + n[name] * words * 4])
    json.dump({"ended": ended, "records": n}, open(os.path.join(d, "info.json"), "w"))
    for f in os.listdir(d):
        if f == "rom.z64" or (f == "ram.bin" and not stop):
            os.remove(os.path.join(d, f))
    print(f"part {part}: {'ended' if ended else 'DID NOT END'}, records {n}", flush=True)
    return ended


def run(a):
    syms = symbols(a.elf)
    os.makedirs(a.out, exist_ok=True)
    slots = list(range(a.jobs))

    def one(part):
        slot = slots.pop()
        try:
            return play(a.rom, syms, a.out, a.variant, a.parts, part, slot, a.maxsecs)
        finally:
            slots.append(slot)
    with cf.ThreadPoolExecutor(a.jobs) as ex:
        return 0 if all(list(ex.map(one, range(a.parts)))) else 1


def load(d, name):
    w = LOGS[name][2]
    b = open(os.path.join(d, name + ".bin"), "rb").read()
    return [struct.unpack_from(f">{w}I", b, i) for i in range(0, len(b), 4 * w)]


def compare(a):
    bad = 0
    total = {}
    parts = sorted(p for p in os.listdir(a.a) if p.startswith("part"))
    if parts != sorted(p for p in os.listdir(a.b) if p.startswith("part")):
        sys.exit("not the same parts")
    for p in parts:
        da, db = os.path.join(a.a, p), os.path.join(a.b, p)
        for d in (da, db):
            if not json.load(open(os.path.join(d, "info.json")))["ended"]:
                print(f"{d}: did not reach its end")
                bad += 1
        # (the end is noticed some frames after it comes, not always the same number: only what's before it counts)
        legs, end = [r[2] for r in load(da, "state")], []
        for d in (da, db):
            l = [r[2] for r in load(d, "state")]
            end.append(l.index(0xFFFF) if 0xFFFF in l else len(l))
        for name in LOGS:
            la, lb = (load(d, name)[:e * (3 if name == "aud" else 1)] for d, e in zip((da, db), end))
            if not la or not lb:
                print(f"{p} {name}: EMPTY")
                bad += 1
                continue
            # (the audio record's last word is the game's frame; all of them count)
            diff = [i for i in range(min(len(la), len(lb))) if la[i] != lb[i]]
            total[name] = total.get(name, 0) + min(len(la), len(lb))
            if diff or len(la) != len(lb):
                bad += 1
                i = diff[0] if diff else min(len(la), len(lb))
                leg = legs[min(i if name != "aud" else i // 3, len(legs) - 1)]
                print(f"{p} {name}: DIFFERENT, {len(diff)} of {len(la)}/{len(lb)} records, from {i} (scene leg {leg})")
                if diff:
                    print("   ", [hex(x) for x in la[i]], "\n   ", [hex(x) for x in lb[i]])
    print(("DIFFERENT" if bad else "SAME") + ": " + ", ".join(f"{v} {k} records" for k, v in total.items()))
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("run")
    for n in ("rom", "elf", "out"):
        r.add_argument(n)
    r.add_argument("--parts", type=int, default=8)
    r.add_argument("--jobs", type=int, default=3)
    r.add_argument("--variant", default="s0", help="s: adult by day, c: child at night; then the sound setting 0-3")
    r.add_argument("--maxsecs", type=int, default=4800)
    c = sub.add_parser("compare")
    c.add_argument("a")
    c.add_argument("b")
    t = sub.add_parser("stop")
    for n in ("rom_a", "elf_a", "rom_b", "elf_b", "out"):
        t.add_argument(n)
    t.add_argument("part", type=int)
    t.add_argument("frame", type=int, help="the record's number, as compare prints it")
    t.add_argument("--parts", type=int, default=8)
    t.add_argument("--variant", default="s0")
    t.add_argument("--show", type=int, default=20)
    t.add_argument("--maxsecs", type=int, default=600)
    a = ap.parse_args()
    return {"run": run, "compare": compare, "stop": stop}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
