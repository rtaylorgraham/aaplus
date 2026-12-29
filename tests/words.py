#!/usr/bin/env python3
"""Writing that our own letters lack (Arabic, Hebrew, Thai, Chinese ...) on the driver display's card: src/words.c and src/strip.c against a real Qt 5.1,
which is what the unit has. Needs the 32-bit Qt 5.1 for MSVC 2010, whose folder is given or stands in QT51; without it this does nothing. The font is best Volvo's own (VolvoSansGlobalMedium.ttf of a unit).
python tests/words.py [folder] [font file]"""
import os, subprocess, sys
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(HERE, "build", "host"); os.makedirs(OUT, exist_ok=True)
QT = (sys.argv[1:2] or [os.environ.get("QT51", "")])[0]; FONT = (sys.argv[2:3] or [os.environ.get("QT51_FONT", "-")])[0]
if os.name != "nt" or not os.path.isfile(os.path.join(QT, "bin", "Qt5Gui.dll")): print("ok    (no 32-bit Qt 5.1 here: not tested)"); sys.exit(0)
EXE = os.path.join(OUT, "words_host.exe"); bad = []
def ok(what, good, more=""): print(("ok    " if good else "FAIL  ") + what + ("" if good else "  -> " + str(more)[:600])); good or bad.append(what)
p = subprocess.run([sys.executable, "-m", "ziglang", "cc", "-target", "x86-windows-gnu", "-O2", "-Wall", "-Wextra", "-Wno-unused-parameter", "-Wno-cast-function-type", "-Wno-unknown-attributes", "-fno-sanitize=undefined", "-I", os.path.join(HERE, "tests", "host"),
                    "-I", os.path.join(HERE, "core"), "-I", os.path.join(HERE, "src"), "-o", EXE] + [os.path.join(HERE, *f) for f in (("tests", "words_host.c"), ("core", "util.c"), ("src", "strip.c"), ("src", "lanes.c"), ("src", "round.c"))], capture_output=True, text=True, errors="replace")
if p.returncode: sys.exit("it does not build:\n" + p.stderr)
CARDS = {"arabic": ("350 \u0645", "\u0634\u0627\u0631\u0639 \u0627\u0644\u0645\u0644\u0643 \u0641\u0647\u062f"), "persian": ("\u06f3\u06f5\u06f0 \u0645\u062a\u0631", "\u062e\u06cc\u0627\u0628\u0627\u0646 \u0622\u0632\u0627\u062f\u06cc"),
         "hebrew": ("350 \u05de\u05f3", "\u05e8\u05d7\u05d5\u05d1 \u05d3\u05d9\u05d6\u05e0\u05d2\u05d5\u05e3 12"), "hindi": ("350 \u092e\u0940", "\u092e\u0939\u093e\u0924\u094d\u092e\u093e \u0917\u093e\u0902\u0927\u0940 \u092e\u093e\u0930\u094d\u0917"),
         "thai": ("350 \u0e21.", "\u0e16\u0e19\u0e19\u0e2a\u0e38\u0e02\u0e38\u0e21\u0e27\u0e34\u0e17"), "chinese": ("350 \u7c73", "\u5357\u4eac\u4e1c\u8def"), "japanese": ("350 m", "\u660e\u6cbb\u901a\u308a"), "korean": ("350 m", "\uac15\ub0a8\ub300\ub85c"),
         "georgian": ("350 \u10db", "\u10e0\u10e3\u10e1\u10d7\u10d0\u10d5\u10d4\u10da\u10d8\u10e1"), "armenian": ("350 \u0574", "\u0531\u0562\u0578\u057e\u0575\u0561\u0576"),
         "long": ("350 m", "\u0634\u0627\u0631\u0639 \u0627\u0644\u0645\u0644\u0643 " * 6), "long-chinese": ("350 m", "\u5357\u4eac\u4e1c\u8def" * 9), "swedish": ("350 m", "\u00d6stra \u00c5gatan"), "russian": ("350 \u043c", "\u0443\u043b. \u0412\u0435\u0442\u0435\u0440\u0430\u043d\u043e\u0432")}
W, H = 640, 480
def run(how, *cards):
    """for each card two pictures: before the page's thread has drawn, and after"""
    f = os.path.join(OUT, "words.out")
    if os.path.exists(f): os.remove(f)
    # the texts go as UTF-8: the C library would turn them into the PC's own letters
    args = [x for d, r, *l in cards for x in ("3", d, r, l[0] if l else "")]      # with a fourth: that song below the map, or the lanes
    open(f + ".args", "wb").write(b"\0".join(x.encode() for x in args))
    p = subprocess.run([EXE, os.path.join(QT, "bin"), f, FONT, how, "@" + f + ".args"], capture_output=True, text=True, errors="replace", timeout=60, env=dict(os.environ, QT_QPA_PLATFORM_PLUGIN_PATH=os.path.join(QT, "plugins", "platforms"), QT_QPA_PLATFORM=os.environ.get("QT51_PLATFORM", "windows")))
    b = open(f, "rb").read() if os.path.exists(f) else b""; n = W * H * 4; s = [b[i:i + n] for i in range(0, len(b), n)]
    return p.returncode, p.stdout, list(zip(s[::2], s[1::2]))
KNOWN = ("log [strip] no Japanese letters: letters-ja.bin cannot be read", "log [words] the unit's Qt draws writing that our letters lack")
def logged(said): return [l for l in said.splitlines() if "log" in l and l not in KNOWN]
def ink(s, x0, y0, x1, y1): return sum(min(s[(y * W + x) * 4:(y * W + x) * 4 + 3]) > 60 for y in range(y0, y1) for x in range(x0, x1))
DIST, ROAD, SONG = (194, 54, 522, 94), (194, 96, 522, 134), (100, 370, 540, 410)
code, said, got = run("beat", *CARDS.values())
ok("it runs", code == 0 and len(got) == len(CARDS), (code, said))
now = dict(zip(CARDS, got))
ok("nothing in the log but that there are no Japanese letters here, and that the unit draws", not logged(said), logged(said))
lacking = dict(zip(CARDS, run("lacks=drawText", *CARDS.values())[2]))      # the same with question marks
for name, (before, after) in now.items():
    own = name in ("swedish", "russian")
    ok("%s: %s" % (name, "our own letters, at once" if own else "nothing until it is drawn, then the street"), (before == after if own else ink(before, *ROAD) == 0) and ink(after, *ROAD) > 60 and (after == lacking[name][1]) == own, (ink(before, *ROAD), ink(after, *ROAD)))
    if CARDS[name][0].isascii(): ok("  the distance in our own", ink(before, *DIST) > 60 and before[54 * W * 4:94 * W * 4] == after[54 * W * 4:94 * W * 4])
    else: ok("  the distance as well", ink(after, *DIST) > 60, ink(after, *DIST))
if FONT != "-": ok("the tails below the line are whole, whichever way Qt draws them", all(ink(now[k][1], 194, 125, 522, 134) > 4 for k in ("arabic", "persian", "thai", "georgian")), {k: ink(now[k][1], 194, 125, 522, 134) for k in ("arabic", "persian", "thai", "georgian")})
ok("all look different", len({a for _, a in got}) == len(got))
ok("what is too long stays inside", all(ink(now[k][1], 523, 50, 540, 134) == 0 for k in ("long", "long-chinese")))
code, said, got = run("late", CARDS["arabic"]); ok("the page's thread does not come: no street, no harm", code == 0 and got[0][0] == got[0][1] and ink(got[0][1], *ROAD) == 0)
code, said, got = run("lacks=drawText", CARDS["arabic"]); ok("a unit without one of the functions: question marks, as before", code == 0 and ink(got[0][1], *ROAD) > 60, said)
code, said, got = run("lacks=drawText", CARDS["arabic"], CARDS["thai"]); ok("  and from the second street on at once", ink(got[1][0], *ROAD) > 60 and got[1][0] == got[1][1])
street = CARDS["arabic"][1]; far = lambda s: s[54 * W * 4:94 * W * 4]
code, said, got = run("beat", ("350 \u0645", street), ("340 \u0645", street), ("340 \u0645", street, "lanes 1 1 2 3"), ("90 \u0645", CARDS["hebrew"][1]))
ok("the distance changes: the last one stays until the new one is drawn, no blinking", far(got[1][0]) == far(got[0][1]) != far(got[1][1]) and ink(got[1][0], *ROAD) > 60)
ok("nor when lanes come beside it", ink(got[2][0], 194, 54, 300, 94) == ink(got[1][1], 194, 54, 300, 94))
ok("another street: neither the old one nor its distance", ink(got[3][0], *ROAD) == 0 and ink(got[3][0], *DIST) == 0 and ink(got[3][1], *ROAD) > 60)
code, said, got = run("beat", CARDS["swedish"], ("340 \u0645", CARDS["swedish"][1])); ok("a distance of long ago does not come back", ink(got[1][0], *DIST) == 0)
code, said, got = run("beat", ("20 \u0645", street), ("", CARDS["hebrew"][1]), ("900 \u0645", CARDS["hebrew"][1]))
ok("a turn that comes before its distance: not with that of the last turn", ink(got[2][0], *DIST) == 0 and ink(got[2][1], *DIST) > 60, ink(got[2][0], *DIST))
one_, two_ = ("350 \u0645", street), ("90 \u05de\u05f3", CARDS["hebrew"][1]); ok("a street that changes while the last is still to be drawn", run("hurry", one_, two_)[2][1][1] == run("beat", two_)[2][0][1])
code, said, got = run("beat", CARDS["arabic"], CARDS["swedish"], CARDS["hebrew"], CARDS["arabic"]); ok("one after the other", got[0][1] == got[3][1] and got[0][1] != got[2][1] and got[1][1] == now["swedish"][1])
code, said, got = run("beat", ("350 \u0645", "\u0634\u0627\u0631\u0639 \u0627\u0644\u0645\u0644\u0643", "\u5357\u4eac\u4e1c\u8def")); ok("the street on the map and the song below it", ink(got[0][0], *SONG) == 0 and ink(got[0][1], *SONG) > 60 and ink(got[0][1], *ROAD) > 60, said)
code, said, got = run("beat", ("350 \u7c73", "\u5357\u4eac\u4e1c\u8def", "lanes 1 1 2 3"), ("350 \u7c73", "\u5357\u4eac\u4e1c\u8def")); a, b = got[0][1], got[1][1]; left = min(x for x in range(300, 522) if ink(a, x, 54, x + 1, 94) and not ink(b, x, 54, x + 1, 94))
ok("the lanes keep clear of a distance in other writing", ink(a, 194, 54, left, 94) == ink(b, 194, 54, 522, 94) and not ink(a, left - 8, 54, left, 94), left)
code, said, got = run("beat", CARDS["arabic"]); ok("nothing about it in the log but that", "Arab" not in said and "\u0634" not in said and not logged(said), said)
try:
    from PIL import Image
    im = Image.new("RGB", (900, 92 * ((len(CARDS) + 1) // 2)))
    for i, (k, (_, a)) in enumerate(now.items()): im.paste(Image.frombytes("RGB", (W, H), a, "raw", "BGRX").crop((95, 46, 545, 138)), (i % 2 * 450, i // 2 * 92))
    im.save(os.path.join(OUT, "words.png"))
except ImportError: pass
print("%d failed" % len(bad) if bad else "all ok"); sys.exit(1 if bad else 0)
