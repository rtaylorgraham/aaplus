#!/usr/bin/env python3
"""The driver display's surface (src/clusterout.c), built for the PC, against a stand-in for the unit's GraphicsLib.dll
(clusterout_host.c): the order of the calls, a refusal at every step, a close at every point, the care file, and every point of
the picture against the same arithmetic done here.  python tests/clusterout.py"""
import os, random, struct, subprocess, sys
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(HERE, "build", "host"); os.makedirs(OUT, exist_ok=True)
EXE = os.path.join(OUT, "clusterout_host.exe")
W, H, BLACK = 640, 480, 0xFF000000
bad = 0


def ok(what, good, more=""):
    global bad
    if good: print("ok   " + what)
    else: bad += 1; print("FAIL " + what + ("\n       " + str(more)[:1500] if more != "" else ""))


def build():
    src = [os.path.join(HERE, "tests", "clusterout_host.c"), os.path.join(HERE, "core", "util.c"), os.path.join(HERE, "src", "strip.c"), os.path.join(HERE, "src", "words.c"), os.path.join(HERE, "src", "lanes.c"), os.path.join(HERE, "src", "round.c"), os.path.join(HERE, "src", "clusterout.c"), os.path.join(HERE, "src", "strip.h"), os.path.join(HERE, "src", "lanes.h"), os.path.join(HERE, "src", "round.h"), os.path.join(HERE, "src", "signs.h"), os.path.join(HERE, "src", "letters.h"), os.path.join(HERE, "src", "cluster.h"),
           os.path.join(HERE, "src", "unit.h"), os.path.join(HERE, "tests", "host", "ihu", "ihu.h")]
    if os.path.exists(EXE) and os.path.getmtime(EXE) > max(os.path.getmtime(f) for f in src): return
    # the first time zig builds its 32-bit C library, which takes minutes; after that seconds
    cmd = [sys.executable, "-m", "ziglang", "cc", "-target", "x86-windows-gnu", "-O2", "-Wall", "-Wextra", "-Wno-unused-parameter", "-fno-sanitize=undefined",
           "-I", os.path.join(HERE, "tests", "host"), "-I", os.path.join(HERE, "core"), "-I", os.path.join(HERE, "src"), "-o", EXE] + src[:6]
    p = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
    if p.returncode: sys.exit("the stand-in does not build:\n" + p.stdout + p.stderr)
    ok("builds without a warning", "warning" not in p.stderr, p.stderr)


def picture(name, w, h, y_row, uv_row, crop, rows=None):
    """rows(plane, width) -> the bytes of one row, the same in every row; without it noise. What lies beyond a row's end is noise."""
    ch, cw = (h + 1) // 2, (w + 1) // 2
    y = bytearray(random.randbytes(y_row * h)); u = bytearray(random.randbytes(uv_row * ch)); v = bytearray(random.randbytes(uv_row * ch))
    if rows:
        for r in range(h): y[r * y_row:r * y_row + w] = rows(0, w)
        for r in range(ch): u[r * uv_row:r * uv_row + cw] = rows(1, cw); v[r * uv_row:r * uv_row + cw] = rows(2, cw)
    path = os.path.join(OUT, name + ".yuv")
    open(path, "wb").write(struct.pack("<8i", w, h, y_row, uv_row, *crop) + y + u + v)
    return path, (w, h, y_row, uv_row, crop, y, u, v)


def run(pic, *knobs):
    res = os.path.join(OUT, "clusterout.out")
    if os.path.exists(res): os.remove(res)
    p = subprocess.run([EXE, pic, res] + list(knobs), capture_output=True, text=True, errors="replace", timeout=120)
    lines = p.stdout.splitlines()
    calls = [l for l in lines if not l.startswith("log")]
    left = dict(kv.strip().split(" ") if kv.strip().count(" ") == 1 else (kv.strip().rsplit(" ", 1)) for kv in calls[-1][6:].split(",")) if calls and calls[-1].startswith("left:") else {}
    return p.returncode, calls, {k: int(v) for k, v in left.items()}, lines, (open(res, "rb").read() if os.path.exists(res) else None)


def clamp(v): return 0 if v < 0 else 255 if v > 255 else v
def point(y, u, v):
    l = 298 * (y - 16) + 128
    return BLACK | clamp((l + 409 * (v - 128)) >> 8) << 16 | clamp((l - 100 * (u - 128) - 208 * (v - 128)) >> 8) << 8 | clamp((l + 516 * (u - 128)) >> 8)


def place(i, step, most):
    at = i * step + (step >> 1)
    at = 0 if at < 32768 else at - 32768
    s, part = at >> 16, at >> 8 & 255
    return (most - 1, 0) if s >= most - 1 else (s, part)


def expected(pic):
    w, h, y_row, uv_row, (cx, cy, cw, ch), Y, U, V = pic
    if cw <= 0 or ch <= 0: cx, cy, cw, ch = 0, 0, w, h
    ow, oh = W, H
    if cw * H > ch * W: oh = ch * W // cw & ~1
    else: ow = cw * H // ch & ~1
    ox, oy = (W - ow) // 2, (H - oh) // 2
    sx, sy = (cw << 16) // ow, (ch << 16) // oh
    out = [BLACK] * (W * H)
    cols = [place(x, sx, cw) for x in range(ow)]
    for r in range(oh):
        s, fy = place(r, sy, ch); s += cy
        a = s * y_row; b = a + y_row if fy else a; c = (s >> 1) * uv_row
        for x in range(ow):
            t, fx = cols[x]; t += cx; n = t + 1 if fx else t
            l = ((Y[a + t] * (256 - fx) + Y[a + n] * fx) * (256 - fy) + (Y[b + t] * (256 - fx) + Y[b + n] * fx) * fy + 32768) >> 16
            out[(oy + r) * W + ox + x] = point(l, U[c + (t >> 1)], V[c + (t >> 1)])
    return out, (ox, oy, ow, oh)


def same(what, pic_path, pic, *knobs):
    code, calls, left, lines, got = run(pic_path, *knobs)
    want, where = expected(pic)
    if got is None or len(got) != W * H * 4: return ok(what, False, "\n".join(lines[-12:]))
    have = struct.unpack("<%dI" % (W * H), got)
    wrong = [i for i in range(W * H) if have[i] != want[i]]
    ok("%s: every point as worked out here, picture at %d,%d %dx%d" % ((what,) + where), not wrong and not trouble(calls),
       wrong and "%d points differ, the first at %d,%d: %08x, expected %08x" % (len(wrong), wrong[0] % W, wrong[0] // W, have[wrong[0]], want[wrong[0]]))


def trouble(calls): return [l for l in calls if l.split(":")[0] in ("TEAR", "WRONG") or l.startswith("OVERRUN") or l.startswith("WRONG")]
def clean(left): return left.get("objects") == 0 and left.get("open") == 0 and left.get("shown") == 0 and left.get("views made") == 0 and left.get("views open") == 0


random.seed(7)
build()
LEVELS = ((16, 235, 81, 145, 41, 210, 0, 255), (128, 128, 90, 54, 240, 16, 0, 255), (128, 128, 240, 34, 110, 146, 255, 0))
bars = lambda p, n: bytes(LEVELS[p][x * 8 // n] for x in range(n))
noise = None
plain, plain_pic = picture("plain", 640, 480, 640, 320, (0, 0, 640, 480), bars)

# ---- the order of the calls ----
code, calls, left, lines, got = run(plain, "pictures=3")
order = [l for l in calls if not l.startswith(("held", "left", "load"))]
want = ["file+ through", "log_flush", "make", "open 1 1", "width", "height", "view_make", "view %x 1228800" % 0x7E000000, "view_make", "view %x 1228800" % 0x7E200000, "log_flush", "opened 1",
        "show 0", "flip 0 0", "wait", "drawn 1", "flip 0 0", "wait", "drawn 1", "flip 0 0", "wait", "drawn 1",
        "view_close", "view_end", "view_close", "view_end", "hide 0", "end", "file-", "log_flush", "closed"]
ok("open, three pictures, close: the calls and their order", [l for l in order if l != "log_flush"] == [l for l in want if l != "log_flush"] and not code, order)
ok("the care file is written, straight to the disk, before the first call", order.index("file+ through") < order.index("make"))
ok("the log is on the disk before the first call", "log_flush" in lines[:lines.index("make")])
ok("nothing is shown before the first picture", order.index("show 0") > order.index("opened 1"))
ok("after the close nothing is left, and both buffers are black", clean(left) and left["dark"] == 1 and not trouble(calls), left)
ok("the display is never written while it is shown", not trouble(calls), trouble(calls))

# ---- a refusal at every step ----
for knob, what, may_show in (("nodll=1", "no GraphicsLib.dll", 0), ("missing=Open@NPrimarySurface", "no Open", 0), ("missing=WaitForFlipDone", "no WaitForFlipDone", 0),
                             ("missing=NUGMAccess", "no NUGMAccess", 0), ("missing=Hide", "no Hide", 0), ("missing=VirtualQuery", "no VirtualQuery", 0), ("missing=GetCurrent3D", "no render address", 0),
                             ("open=0", "Open says 0", 0), ("open=2", "Open says 2", 0), ("open=-1", "Open says -1", 0), ("width=800", "800 wide", 0), ("height=600", "600 high", 0), ("width=0", "no width", 0),
                             ("front=0", "no shown buffer", 1), ("front=-2", "a shown buffer at the end of memory", 1), ("same=1", "one buffer only", 1), ("near=1", "buffers that overlap", 1),
                             ("view=1", "the first view refused", 0), ("view=2", "the second view refused", 0), ("null=1", "a view at 0", 0), ("null=2", "the second view at 0", 0),
                             ("query=1", "memory that cannot be asked about", 0), ("query=2", "the second likewise", 0), ("short=1", "a buffer that ends early", 0), ("short=2", "the second ends early", 0),
                             ("free=1", "memory that is not there", 0), ("readonly=2", "memory that cannot be written", 0), ("guard=1", "guarded memory", 0), ("one=1", "two views of one buffer", 0),
                             ("object=1040", "a surface object larger than its place", 0), ("view_object=1040", "a memory object larger than its place", 0)):
    code, calls, left, lines, got = run(plain, knob, "pictures=3", "after=1")
    shown = any(l.startswith("show") for l in calls)
    good = "opened 0" in calls and not any(l.startswith(("flip", "drawn 1")) for l in calls) and clean(left) and not trouble(calls) and not code and (may_show or not shown) and calls.count("drawn 0") == 1
    never = knob.startswith(("nodll", "missing"))
    if never: good = good and not any(l.startswith(("make", "file")) for l in calls)
    else: good = good and left["marker"] == (1 if shown else 0)
    ok("refused: %s -> nothing drawn, everything given back%s" % (what, "" if never else ", the care file %s" % ("stays" if shown else "goes")), good, calls)
code, calls, left, lines, got = run(plain, "late=1", "pictures=2")
ok("a surface that has its memory only when shown: shown at once, black, then pictures", "opened 1" in calls and calls.index("show 0") < calls.index("opened 1") and left["shows"] == 1 and clean(left) and not trouble(calls), calls)
for knob, what in (("null=1", "a view at 0"), ("readonly=2", "memory that cannot be written"), ("view=2", "the second view refused")):
    code, calls, left, lines, got = run(plain, "late=1", knob, "pictures=2")
    ok("the same, and then %s: hidden again, and only memory that was checked is written" % what, not code and "opened 0" in calls and "hide 0" in calls and clean(left) and not trouble(calls) and left["marker"] == 1, calls)
code, calls, left, lines, got = run(plain, "open=0", "twice=1")
ok("after a refusal it is not asked again until it is closed", calls.count("open 1 1") == 1 and calls.count("opened 0") == 2, calls)
code, calls, left, lines, got = run(plain, "rounds=3", "pictures=2")
ok("three times open and close in one run", calls.count("open 1 1") == 3 and calls.count("hide 0") == 3 and calls.count("end") == 3 and clean(left) and not trouble(calls), calls)

# ---- a close at every point, and surprises while it runs ----
code, calls, left, lines, got = run(plain, "pictures=0")
ok("closed before any picture: never shown, never hidden", "opened 1" in calls and not any(l.startswith(("show", "hide", "flip")) for l in calls) and clean(left) and left["dark"] == 1, calls)
code, calls, left, lines, got = run(plain, "pictures=1")
ok("closed after one picture", calls.count("flip 0 0") == 1 and "hide 0" in calls and clean(left) and left["dark"] == 1 and not trouble(calls), calls)
for knob, what in (("foreign=2", "the surface has other memory"), ("stuck=2", "the shown buffer is the one to draw in"), ("slow=2", "changing buffers takes 600 ms"), ("nopicture=1", "no picture at all")):
    code, calls, left, lines, got = run(plain, knob, "pictures=60", "noclose=1", "after=1", "all=1")
    ok("while it runs: %s -> given back at once, nothing after it" % what, calls.count("drawn 0") == 2 and clean(left) and left["dark"] == 1 and not trouble(calls) and left["marker"] == 1
       and calls.index("end") < len(calls) - 1 - calls[::-1].index("drawn 0"), calls[-25:])
code, calls, left, lines, got = run(plain, "stuck=2", "pictures=20", "all=1")
ok("a few pictures that cannot be drawn safely are left out, without an end", calls.count("drawn 1") == 20 and left["flips"] == 2 and clean(left), calls[-8:])
for name, crop, pw, ph in (("left of it", (-2, 0, 640, 480), 640, 480), ("wider than it", (2, 0, 640, 480), 640, 480), ("higher than it", (0, 2, 640, 480), 640, 480), ("too small", (0, 0, 8, 8), 640, 480)):
    path, pic = picture("odd", pw, ph, pw, pw // 2, crop, lambda p, n: bytes([128]) * n)
    code, calls, left, lines, got = run(path, "pictures=2", "noclose=1")
    ok("a part %s: nothing drawn, given back" % name, "drawn 0" in calls and not any(l.startswith("flip") for l in calls) and clean(left) and not trouble(calls), calls)

# ---- care ----
code, calls, left, lines, got = run(plain, "marker=1")
ok("the last run ended in between: held, and the unit is not asked anything", "held 1" in calls and "opened 0" in calls and not any(l.startswith(("load", "make", "open ", "file")) for l in calls) and left["marker"] == 1, calls)
code, calls, left, lines, got = run(plain, "marker=1", "twice=1", "noclose=1")
ok("held: asked twice, refused twice, nothing touched", calls.count("opened 0") == 2 and not any(l.startswith(("load", "make")) for l in calls), calls)
code, calls, left, lines, got = run(plain, "marker=1", "dare=1", "pictures=90")
ok("the user asks again: it opens, and an orderly close takes the file away", "held 0" in calls and "opened 1" in calls and left["marker"] == 0 and calls.count("file-") == 1, calls[:6])
code, calls, left, lines, got = run(plain, "pictures=90")
ok("3 s of pictures, then a close in good order: the file goes", left["marker"] == 0 and calls.count("file-") == 1, calls[-6:])
code, calls, left, lines, got = run(plain, "pictures=700")
ok("23 s of pictures: the file goes", left["marker"] == 0 and calls.count("file-") == 1 and calls.count("file+ through") == 1, calls[-6:])
code, calls, left, lines, got = run(plain, "pictures=20", "ms=2000")
ok("40 s with only 20 pictures, then a close in good order: the file goes then, not before", left["marker"] == 0 and calls.index("file-") > calls.index("hide 0"), calls[-6:])
code, calls, left, lines, got = run(plain, "pictures=700", "rounds=2")
ok("once it has worked, later opens in the same run write no file", calls.count("file+ through") == 1 and left["marker"] == 0, calls[-6:])

# ---- the picture ----
same("colour bars with the ends of the range, 640x480", plain, plain_pic, "pictures=2")
same("the same after an odd number of pictures (the other buffer)", plain, plain_pic, "pictures=3")
path, pic = picture("noise", 640, 480, 704, 368, (0, 0, 0, 0), noise)
same("noise, rows longer than the picture, no part given", path, pic, "pictures=2")
path, pic = picture("part", 800, 480, 800, 400, (80, 0, 640, 480), noise)
same("the middle 640x480 of 800x480, point for point", path, pic, "pictures=2")
ok("which is the phone's map: painted by convert.c, sixteen points at a time", run(path, "pictures=2")[2].get("rows") == 960, run(path, "pictures=2")[2])
path, pic = picture("odd_part", 800, 480, 800, 400, (81, 0, 640, 480), noise)
same("from an odd column, where two points do not share their colours", path, pic, "pictures=2")
ok("so not by convert.c", run(path, "pictures=2")[2].get("rows") == 0)
code, calls, left, lines, got = run(plain, "pictures=301")
ok("the log says how long it takes, and that nobody else drew there", any("the last 300 pictures" in l and " 0 times somebody else" in l for l in lines), [l for l in lines if "surface" in l][-4:])
path, pic = picture("wide", 800, 480, 832, 416, (0, 0, 800, 480), noise)
same("all of 800x480, made smaller with black above and below", path, pic, "pictures=4")
path, pic = picture("tall", 480, 800, 480, 240, (20, 100, 400, 640), noise)
same("a tall part, black left and right", path, pic, "pictures=3")
path, pic = picture("small", 320, 240, 320, 160, (0, 0, 320, 240), noise)
same("320x240 made twice as large", path, pic, "pictures=2")
path, pic = picture("big", 1280, 720, 1280, 640, (160, 0, 960, 720), bars)
same("960x720 of 1280x720 made smaller", path, pic, "pictures=2")
path, pic = picture("odd", 853, 481, 853, 427, (1, 1, 851, 479), noise)
same("odd sizes and an odd place", path, pic, "pictures=2")
print("%d failed" % bad if bad else "all ok")
# ---- the next turn, over the map ----
def line(name, *knobs):
    code, calls, left, lines, got = run(plain, "pictures=2", *knobs)
    base = run(plain, "pictures=2")[4]
    have, was = struct.unpack("<%dI" % (W * H), got), struct.unpack("<%dI" % (W * H), base)
    wide = int(next((l for l in calls if l.startswith("strip")), "strip 0")[6:])
    at = [(i % W, i // W) for i in range(W * H) if have[i] != was[i]]
    xs, ys = [x for x, _ in at], [y for _, y in at]
    try:
        from PIL import Image
        Image.frombytes("RGB", (W, H), got, "raw", "BGRX").save(os.path.join(OUT, name + ".png"))
    except ImportError: pass
    return code, wide, (min(xs), min(ys), max(xs), max(ys)) if at else None, trouble(calls), {p >> 24 for p in have}
c, wide, box, wrong, top = line("line-short", "sign=3", "distance=300 m", "road=Molenstraat")
ok("the next turn lies along the upper edge between the gauges, and nothing else of the map changes", not c and not wrong and wide == 1 and top == {255} and box == (100, 50, 539, 133), (c, wide, box, wrong))
c, wide, box, wrong, top = line("line-long", "sign=13", "distance=1.2 km", "road=towards a street with a name that is far too long for the driver display, exit 14")
ok("a long name stays inside it", not c and not wrong and wide == 1 and box == (100, 50, 539, 133), (c, wide, box, wrong))
def shot(name): from_ = __import__("PIL.Image").Image.open(os.path.join(OUT, name + ".png")).convert("RGB"); return lambda x, y: from_.getpixel((x, y))
def white(at, x0, y0, x1, y1, least=235): return sum(min(at(x, y)) >= least for y in range(y0, y1) for x in range(x0, x1))
c, wide, box, wrong, top = line("line-lanes", "sign=3", "distance=300 m", "road=Molenstraat", "lanes=2 1 D"); a, b = shot("line-lanes"), shot("line-short")
ok("the lanes are at the right of the upper line: the one to take is white, the others are dim", not c and not wrong and box == (100, 50, 539, 133)
   and white(a, 488, 56, 522, 96) > 80 and not white(a, 420, 56, 486, 96) and white(a, 420, 56, 486, 96, 110) > 100, (white(a, 488, 56, 522, 96), white(a, 420, 56, 486, 96), white(a, 420, 56, 486, 96, 110)))
ok("what was there before stays as it was", all(a(x, y) == b(x, y) for y in range(50, 134) for x in range(100, 415)))
c, wide, box, wrong, top = line("line-many", "sign=3", "distance=300 m, exit 2", "road=Molenstraat", "lanes=" + " ".join(["1"] * 12)); line("line-exit", "sign=3", "distance=300 m, exit 2", "road=Molenstraat"); a, b = shot("line-many"), shot("line-exit")
ok("more lanes than there is room for are left out", not wrong and all(a(x, y) == b(x, y) for y in range(50, 134) for x in range(100, 540)))
c, wide, box, wrong, top = line("line-only", "lanes=2 1 D"); ok("lanes alone are shown too", wide == 1 and white(shot("line-only"), 488, 56, 522, 96) > 80)
c, wide, box, wrong, top = line("line-own", "sign=3", "own=1", "distance=300 m", "road=Molenstraat"); a = shot("line-own")
ok("the car's own arrow takes the place of ours", white(a, 138, 82, 158, 102) == 400 and white(a, 118, 62, 178, 122) == 400, (white(a, 138, 82, 158, 102), white(a, 118, 62, 178, 122)))
grounds = []
for clear in (0, 20, 50, 100): line("line-clear%d" % clear, "sign=3", "distance=300 m", "road=Molenstraat", "clear=%d" % clear); a = shot("line-clear%d" % clear); grounds.append((a(520, 120), white(a, 190, 56, 300, 96)))
line("line-none"); m = shot("line-none")(520, 120); want = [tuple(b + (c - b) * k / 100 for b, c in zip((0x1A, 0x24, 0x44), m)) for k in (0, 20, 50, 100)]
ok("its ground from solid to not there at all, and the writing stays white", all(all(abs(x - y) <= 3 for x, y in zip(g, w)) and n > 200 for (g, n), w in zip(grounds, want)), (grounds, want))
ok("without a turn there is nothing", line("line-none")[1:3] == (0, None))
# ---- the song, below the map ----
def red(at): return [(x, y) for y in range(362, 480) for x in range(W) if at(x, y)[0] == 0xC0 and at(x, y)[1] == 0x40]
c, wide, box, wrong, top = line("song-art", "title=Magic Order", "artist=Argy", "art=1"); a, none = shot("song-art"), shot("line-none")
ok("the song: the map above it is whole, below it is dark from edge to edge", not c and not wrong and top == {255} and box[1] == 362 and box[3] == 479 and all(max(a(x, y)) < 30 for y in (362, 363, 416, 479) for x in range(W)), (c, box, wrong))
r = red(a); ok("its cover is whole, above the car's frame", len(r) == 44 * 44 and max(y for _, y in r) < 411 and min(x for x, _ in r) >= 100, (len(r), r[:1], r[-1:]))
ok("the title in white, who plays in grey below it", white(a, 152, 362, 540, 392) > 200 and not white(a, 152, 392, 540, 416) and white(a, 152, 392, 540, 416, 150) > 60, (white(a, 152, 362, 540, 392), white(a, 152, 392, 540, 416), white(a, 152, 392, 540, 416, 150)))
def gaps(at, x0, x1): r = [y for y in range(362, 417) if any(max(at(x, y)) > 90 for x in range(x0, x1))]; return r[0] - 362, 416 - r[-1]      # above and below what stands there, in the rows that are seen in the car
line("song-mid", "title=Wild Horses", "artist=The Stones", "art=1"); a = shot("song-mid"); line("song-mid-1", "title=Wild Horses"); b = shot("song-mid-1")
ok("the cover and what is written stand in the middle of the band that is seen, rows 362 to 416 (on a photograph)", all(abs(t - u) <= 2 for t, u in (gaps(a, 100, 144), gaps(a, 152, 540), gaps(b, 100, 540))), (gaps(a, 100, 144), gaps(a, 152, 540), gaps(b, 100, 540)))
line("song-plain", "title=Magic Order"); a = shot("song-plain"); ok("without a cover the title begins at the left", not red(a) and white(a, 100, 364, 152, 410) > 60)
c, wide, box, wrong, top = line("song-long", "title=" + "A song with a very long name " * 5, "artist=" + "Somebody " * 18, "art=1"); a = shot("song-long"); ok("long names stay beside it", not c and not wrong and not white(a, 540, 362, W, 480, 40) and len(red(a)) == 44 * 44)
line("song-turn", "title=Magic Order", "artist=Argy", "art=1", "sign=3", "distance=300 m", "road=Molenstraat"); a, b, d = shot("song-turn"), shot("line-short"), shot("song-art")
ok("the turn is where it was, and the song too", all(a(x, y) == b(x, y) for y in range(0, 362, 2) for x in range(0, W, 3)) and all(a(x, y) == d(x, y) for y in range(362, 480, 2) for x in range(0, W, 3)))
line("song-light", "title=Magic Order", "artist=Argy", "art=1", "light=1"); a = shot("song-light")
ok("in the light theme it is light from edge to edge, and what is written dark", all(min(a(x, y)) > 220 for y in (362, 363, 416, 479) for x in range(W)) and sum(max(a(x, y)) < 60 for y in range(364, 410) for x in range(152, 540)) > 60 and len(red(a)) == 44 * 44 and all(a(x, y) == d(x, y) for y in range(0, 362, 2) for x in range(0, W, 3)))
line("song-dusk", "title=Magic Order", "artist=Argy", "art=1", "light=2"); a = shot("song-dusk"); ok("dusk while a song plays: the same one, written anew", all(a(x, y) == d(x, y) for y in range(362, 480) for x in range(W)))
# ---- the song alone, with how far it is ----
def alone(name, at, lasts, *more): line(name, "title=Magic Order", "artist=Argy", "art=1", "alone=1", "at=%d" % at, "lasts=%d" % lasts, *more); return shot(name)
a = alone("alone-none", 0, 0); ok("neither how far nor how long is known: nothing below the song", all(max(a(x, y)) < 30 for y in range(296, 480) for x in range(W)))
a = alone("alone-half", 117, 234); lit = [x for x in range(W) if min(a(x, 307)) > 235]; ok("half of the bar is lit, the rest is dim", lit == list(range(100, 320)) and all(40 < max(a(x, 307)) < 130 for x in range(320, 540)), (lit[:1], lit[-1:], a(400, 307)))
grey = lambda at, x0, x1: sum(max(at(x, y)) > 140 for y in range(314, 348) for x in range(x0, x1)); ok("how far at the left, how long at the right, nothing between them, all above the car's frame", grey(a, 100, 170) > 60 and grey(a, 470, 540) > 60 and not grey(a, 180, 460) and all(max(a(x, y)) < 30 for y in range(348, 480) for x in range(W)), (grey(a, 100, 170), grey(a, 470, 540)))
a = alone("alone-end", 500, 234); ok("never past the end", all(min(a(x, 307)) > 235 for x in range(100, 540)) and max(a(540, 307)) < 30)
a = alone("alone-radio", 75, 0); ok("a length that is not known: how far, without a bar", max(a(x, 307)[0] for x in range(W)) < 30 and grey(a, 100, 170) > 60 and not grey(a, 180, 540))
a = alone("alone-long", 359999, 359999); ok("a hundred hours fit", grey(a, 100, 220) > 120 and grey(a, 420, 540) > 120 and not grey(a, 230, 410))
a = alone("alone-light", 117, 234, "light=1"); ok("on light it is dark", max(a(200, 307)) < 60 and min(a(400, 307)) > 120 and min(a(50, 307)) > 220)
# ---- on its own cover, blurred ----
a = alone("cover-two", 117, 234, "cover=3"); far = lambda p, q: max(abs(u - v) for u, v in zip(p, q))
ok("the cover lies over all of it: blue at the left, orange at the right, no edge between them", a(20, 60)[2] > 60 > a(20, 60)[0] and a(620, 60)[0] > 60 > a(620, 60)[2] and max(far(a(x, 60), a(x + 1, 60)) for x in range(W - 1)) <= 6 and max(far(a(5, y), a(5, y + 1)) for y in range(479)) <= 6, (a(20, 60), a(620, 60)))
ok("beside the song, above it and below it are the same ground", all(far(a(x, y), a(x, 60)) <= 4 for x in (20, 99, 541, 620) for y in (150, 165, 200, 292, 300, 330, 347, 349, 470)))
ok("the cover itself is as sharp as before", a(100, 200) == (0x20, 0x60, 0xF0) and a(199, 200) == (0xF0, 0xA0, 0x20))
a = alone("cover-white", 117, 234, "cover=2"); b = alone("cover-day", 117, 234, "cover=2", "light=1")
ok("a white cover is dark enough for white letters", all(max(a(x, y)) < 100 for y in (10, 150, 340, 470) for x in (10, 300, 630)) and white(a, 208, 176, 540, 226) > 200 and [x for x in range(W) if min(a(x, 307)) > 235] == list(range(100, 320)), a(10, 10))
ok("and it is the same by day", all(a(x, y) == b(x, y) for y in range(0, 480, 3) for x in range(0, W, 3)))
line("cover-none", "title=Magic Order", "alone=1", "cover=1"); a = shot("cover-none"); ok("a song without a cover: plain", all(max(a(x, y)) < 30 for y in (10, 150, 340, 470) for x in (10, 300, 630)))
ok("broken text does no harm there either", not line("song-odd", "title=\x01~\x7f" * 40, "artist=\x80")[3])
ok("broken text does no harm", not line("line-odd", "sign=99", "distance=\x01", "road=~\x7f" * 60)[3])

# ---- Japanese streets: letters-ja.bin (tools/make-letters-ja.py), read at the first letter that letters.h lacks ----
JA = os.path.join(HERE, "assets", "letters-ja.bin")
def ja(name, road, *knobs): return line(name, "sign=3", "distance=300 m", "road_hex=" + road.encode().hex(), *knobs)
def same_line(a, b): a, b = shot(a), shot(b); return all(a(x, y) == b(x, y) for y in range(50, 134) for x in range(100, 540))
ROUTE = "国道1号"                    # the number 1 national road
ja("line-ja-none", ROUTE); line("line-ja-asked", "sign=3", "distance=300 m", "road=??1?")
ok("without the file a Japanese street is question marks, as before", same_line("line-ja-none", "line-ja-asked"))
c, wide, box, wrong, top = ja("line-ja", ROUTE, "ja=" + JA)
ok("with it, it is written in its own letters, inside the line", not c and not wrong and wide == 1 and box == (100, 50, 539, 133) and not same_line("line-ja", "line-ja-none"), (c, wide, box, wrong))
ja("line-ja-kana", "ひがしカタカナ", "ja=" + JA); ja("line-ja-kanji", "東京都渋谷区", "ja=" + JA)
ok("each letter its own picture: kana and kanji differ", not same_line("line-ja-kana", "line-ja-kanji"))
ja("line-ja-latin", "Molenstraat", "ja=" + JA)
ok("a street of Latin letters is as before, file or not", same_line("line-ja-latin", "line-short"))
c, wide, box, wrong, top = ja("line-ja-long", "首都高速3号渋谷線　池尻大橋方面　用賀方面", "ja=" + JA)
ok("a long Japanese name stays inside it too", not c and not wrong and box == (100, 50, 539, 133), (c, box, wrong))
bad_ja = os.path.join(OUT, "letters-ja-bad.bin"); open(bad_ja, "wb").write(open(JA, "rb").read()[:5000])
code, calls, left, lines, got = run(plain, "pictures=2", "sign=3", "distance=300 m", "road_hex=" + ROUTE.encode().hex(), "ja=" + bad_ja)
ok("a file cut short is refused, said in the log, and the letters stay question marks", not code and any("not as it should be" in l for l in lines), [l for l in lines if "strip" in l])

# ---- a roundabout: the exit at its real angle, and the ring the right way round ----
# The sign sits at output x 118..178 (centre ~148), y 62..122. The exit arrow reaches out past the ring (which ends 14 from the centre),
# so the outer margins tell left from right. sign 13 = ROUND_LEFT (drive on the left, clockwise), 14 = ROUND_RIGHT.
ROUND_LEFT, ROUND_RIGHT = 13, 14
def arm(a, side):                                       # white in the far-left or far-right margin of the icon, at its middle height
    return white(a, 163, 84, 177, 100, 200) if side == "right" else white(a, 119, 84, 133, 100, 200)
def roundabout(name, sign, angle, exit=0):
    c, wide, box, wrong, top = line(name, "sign=%d" % sign, "angle=%d" % angle, "exit=%d" % exit, "distance=300 m", "road=Kreisverkehr")
    a = shot(name)
    return a, wide, wrong, arm(a, "left"), arm(a, "right")
# right-hand traffic (Germany): counter-clockwise. 1st exit is to the right, 3rd to the left.
a, wide, wrong, L, R = roundabout("round-r-1st", ROUND_RIGHT, 90)
ok("roundabout, right-hand traffic, near exit: the arrow points right", not wrong and wide == 1 and R > L + 8 and R > 10, (L, R))
a, wide, wrong, L, R = roundabout("round-r-3rd", ROUND_RIGHT, 270)
ok("roundabout, right-hand traffic, far exit: the arrow points left", not wrong and L > R + 8 and L > 10, (L, R))
a, wide, wrong, L, R = roundabout("round-r-straight", ROUND_RIGHT, 180)
ok("roundabout, straight through: the arrow goes neither hard left nor hard right", abs(L - R) <= 6 and white(a, 140, 62, 156, 82, 200) > 6, (L, R, white(a, 140, 62, 156, 82, 200)))
line("round-r-after", "sign=14", "angle=270", "before=90", "distance=300 m", "road=Kreisverkehr"); a, b = shot("round-r-after"), shot("round-r-3rd")
ok("after another exit and another distance: the same picture as at once", all(a(x, y) == b(x, y) for y in range(62, 122) for x in range(118, 178)))
# left-hand traffic (UK): clockwise, the mirror. The same near exit is now to the left.
a, wide, wrong, L, R = roundabout("round-l-1st", ROUND_LEFT, 90)
ok("roundabout, left-hand traffic mirrors it: the near exit points left", not wrong and L > R + 8 and L > 10, (L, R))
# a different exit must look different (the angle is really used): a back-right exit leans right, a back-left one leans left
def halves(a): return (white(a, 118, 94, 148, 120, 200), white(a, 148, 94, 178, 120, 200))      # (lower-left, lower-right) of the icon
nL = halves(roundabout("round-r-a", ROUND_RIGHT, 45)[0]); fL = halves(roundabout("round-r-b", ROUND_RIGHT, 315)[0])
ok("different exits of the same roundabout are drawn differently", nL != fL and nL[1] > nL[0] and fL[0] > fL[1], (nL, fL))
# a number of the exit without an angle is no ground for an arrow (seen in a car: Waze says 5 at the second exit of three, and the arrow made from it pointed down and right)
up = lambda a: white(a, 138, 66, 158, 78, 200)          # above the ring, where an arrow straight ahead is
for n in (1, 2, 5):
    a, wide, wrong, L, R = roundabout("round-l-exit%d" % n, ROUND_LEFT, 0, n); ok("no angle, exit %d: the ring alone, no arrow rather than a wrong one" % n, not L and not R and not up(a) and white(a, 130, 70, 166, 110, 200) > 60, (L, R, up(a)))
a, wide, wrong, L, R = roundabout("round-l-180", ROUND_LEFT, 180, 2); ok("with an angle of 180: straight over, and the arrow's tip is inside the sign", abs(L - R) <= 6 and up(a) > 20 and not white(a, 118, 62, 178, 64, 200), (L, R, up(a)))
a, wide, wrong, L, R = roundabout("round-l-135", ROUND_LEFT, 135, 1); ok("135: up and to the left", not R and white(a, 118, 62, 140, 84, 200) > 20, (L, R, up(a)))

sys.exit(1 if bad else 0)
