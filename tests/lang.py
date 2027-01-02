#!/usr/bin/env python3
"""The other languages (lang/): every text of the app is in every file and nothing else is, and on every page each text is in that
language, whole, and where it belongs.  python tests/lang.py [pt] for one of them; pictures are in build/page/"""
import os
import re
import sys
sys.stdout.reconfigure(encoding="utf-8", errors="replace")
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ.setdefault("QT_QUICK_BACKEND", "software")
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(HERE, "build", "page")
os.makedirs(OUT, exist_ok=True)
fails = []


def check(what, ok, detail=""):
    print(("ok    " if ok else "FAIL  ") + what + ("" if ok else "  -> %s" % (detail,)))
    if not ok: fails.append(what)


def source(*path): return open(os.path.join(HERE, *path), encoding="utf-8").read()
def literals(s): return [x.replace('\\"', '"') for x in re.findall(r'"((?:[^"\\]|\\.)*)"', s)]


# ---- the texts of the app, as they are in the program ----
texts = set(re.findall(r'plane\.tr\("([^"]+)"\)', source("qml", "main.qml") + source("qml", "NumberKeys.qml")))
page = re.sub(r"(?<!:)//.*", "", source("qml", "main.qml") + source("qml", "NumberKeys.qml"))
for at in re.finditer(r"\b(?:name|hint|label|texts|model|\? \"Width\")(?::|(?= : \"Height))([^;\n]*(?:\n\s*: now[^\n]*)?)", page): texts |= set(literals(at.group(1)))
texts |= {"Width", "Height", "Next", "Del"}
hint = re.search(r'#define HINT "(.*?)"', source("src", "usb.c")).group(1)
c = re.sub(r'"\s*"', "", source("src", "usb.c").replace(" HINT ", ' "%s" ' % hint).replace("HINT", '"%s"' % hint)) + source("src", "session.c") + re.sub(r"LOG\(.*", "", source("src", "net.c"))
for at in re.finditer(r"\bui_link\(\d, ([^;]*);|session_drop\(([^;]*);|heads\[\] = \{([^}]*)\}|fmt\((?:text, cap|d, sizeof d), ([^;]*);|int meaning|return e == 10061([^;]*);", c): texts |= set(literals(" ".join(x or "" for x in at.groups())))
core = source("core", "aa.c")
texts |= set(literals(re.search(r"late\[\] = \{(.*?)\};", core, re.S).group(1))) | set(re.findall(r'set_stage\(s, AA_ENDED, "([^"]+)"', core)) | {"nothing heard from the phone any more"}
texts |= set(literals(re.search(r"words\[AA_SIGNS\] = \{(.*?)\}", source("src", "dim.c"), re.S).group(1))) | {"exit %d"}
# what is the same everywhere, a number, or for who has written that setting by hand
texts -= {"", "%s", "+", "\\u2212", "-10", "-1", "+1", "+10", "Wi-Fi", "DPI", " dpi", "30", "60", "480p", "720p", "1080p", "Android Auto", "home", "settings", "log", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
          "Waiting for the car to switch it over (take_over = 0).", "refused: the phone is there, but its head unit server is not started"}

# only the build that connects without a cable says these, a test so far: they stay English
texts -= {"Force Wi-Fi"} | {t for t in texts if re.search(r"[Ww]ithout a cable|It connects by itself once the car has it in Bluetooth|with the address that was typed in", t)}


def words(f):
    lines = [x for x in source("lang", f).splitlines() if x.strip() and x[0] != ";"]
    return [tuple(x.strip() for x in l.split("=", 1)) for l in lines if "=" in l], [l for l in lines if "=" not in l]


files = sorted(os.listdir(os.path.join(HERE, "lang")))
only = sys.argv[1:]
check("there are languages, each a file .txt named by its letters", files and all(re.match(r"[a-z]{2,3}(-\w+)?\.txt$", f) for f in files), files)
said = {}
for f in files:
    if only and f[:-4] not in only: continue
    pairs, odd = words(f); w = said[f[:-4]] = dict(pairs)
    check("%s: nothing but lines English = translation, each once, %d of them" % (f, len(w)), not odd and len(w) == len(pairs) and all(b for a, b in pairs), odd)
    check("%s: every text of the app" % f, not texts - set(w), sorted(texts - set(w)))
    check("%s: and no text that the app does not have" % f, not set(w) - texts, sorted(set(w) - texts))
    check("%s: numbers in their places" % f, all(re.findall("%.", a) == re.findall("%.", b) for a, b in pairs), [a for a, b in pairs if re.findall("%.", a) != re.findall("%.", b)])
    check("%s: room for all of it" % f, len(w) <= 256 and sum(len(a) + len(b) + 2 for a, b in pairs) < 16000)

try: from PySide6.QtCore import QEventLoop, QObject, QPointF, QTimer, QUrl
except ImportError: print("ok    (no PySide6 here: the pages are not looked at)"); sys.exit(1 if fails else 0)
from PySide6.QtGui import QColor, QFont, QFontDatabase, QGuiApplication  # noqa: E402
from PySide6.QtQml import QQmlExpression  # noqa: E402
from PySide6.QtQuick import QQuickView  # noqa: E402
app = QGuiApplication([])
for f in ("C:/Windows/Fonts/segoeui.ttf",):
    if os.path.exists(f): QFontDatabase.addApplicationFont(f)
app.setFont(QFont("Segoe UI"))
view = QQuickView(); view.setResizeMode(QQuickView.SizeRootObjectToView); view.setColor(QColor("#304050")); view.resize(768, 1024)
view.setSource(QUrl.fromLocalFile(os.path.join(HERE, "qml", "main.qml"))); root = view.rootObject(); view.show()
FULL = dict(safeX=10, safeY=56, safeWidth=748, safeHeight=856, freeY=56, layoutState=4, viewX=10, viewY=56, viewWidth=748, viewHeight=856)
SMALL = dict(safeX=8, safeY=320, safeWidth=748, safeHeight=576, freeY=499, layoutState=3, viewX=8, viewY=499, viewWidth=748, viewHeight=397, knobSize=76, knobY=511, fullX=668, gearX=580)
PLAIN = dict(FULL, version="1", identity=1, stage=0, connected=0, projecting=0, videoBad=0, leaf=0, side=0, advanced=False, asking=0, wireless=1, mic=1, map=3, display=2, mapSong=0, songAlone=0, mapHeld=0, mapView=-1,
             smallDisplay=0, voiceSource=0, voiceLater=0, carAudio=0, radioButton=0, keepRadio=0, mapTouch=0, turnCard=1, mapArea=0, mapWidth=0, mapHeight=0, oldUnit30=0, oldUnit=0, head="", detail="", phone="", dpi=0, carlife=0)
LOOKS = [("no certificate", dict(identity=3)), ("a wrong one", dict(identity=2)), ("no picture", dict(videoBad=1)), ("left alone", dict(videoBad=2)), ("does not start", dict(videoBad=3)), ("connected", dict(stage=6, connected=1)),
         ("settings", dict(leaf=1)), ("settings, a phone", dict(leaf=1, stage=6, connected=1)), ("settings, all", dict(leaf=1, wireless=0, mic=0)), ("whose sound", dict(stage=6, connected=1, carAudio=1)), ("connecting, step 1", dict(stage=2, connected=1, got=1)), ("connecting, step 2", dict(stage=2, connected=1, got=2)), ("connecting, step 3", dict(stage=2, connected=1, got=3)), ("connecting, step 4", dict(stage=2, connected=1, got=4)), ("connecting, step 5", dict(stage=2, connected=1, got=5)), ("connecting, step 6", dict(stage=2, connected=1, got=6)), ("connecting, the first step", dict(stage=1, connected=1, got=0)), ("the warning about calls", dict(stage=6, connected=1, projecting=1, warnY=56, viewX=10, viewY=160, viewWidth=748, viewHeight=752)), ("advanced, at the next start", dict(leaf=1, advanced=True, voiceSource=1, voiceLater=1)), ("log", dict(leaf=2)), ("a question: dpi", dict(leaf=1, asking=1)),
         ("a question: anew", dict(leaf=1, asking=2)), ("a question: how to connect", dict(asking=4)), ("a question: how to connect, cable only", dict(asking=4, wireless=0)), ("a question: weak", dict(leaf=1, asking=3)), ("driver", dict(leaf=1, side=1)), ("driver, all", dict(leaf=1, side=1, turnCard=0, mapSong=1)), ("driver, a test", dict(leaf=1, side=1, mapTouch=1)),
         ("driver, held", dict(leaf=1, side=1, mapHeld=1)), ("driver, song held", dict(leaf=1, side=1, mapHeld=1, mapSong=1, songAlone=1)), ("driver, another view", dict(leaf=1, side=1, mapView=0)), ("driver, small", dict(leaf=1, side=1, smallDisplay=1)), ("driver, off", dict(leaf=1, side=1, map=0)), ("driver, the song alone on an IHU 3.0", dict(leaf=1, side=1, mapSong=1, songAlone=1, oldUnit=1)),
         ("advanced", dict(leaf=1, advanced=True)), ("advanced, a size", dict(leaf=1, advanced=True, mapArea=3, keepRadio=2)), ("advanced, an IHU 3.0", dict(leaf=1, advanced=True, oldUnit30=1)), ("size keys", dict(leaf=1, keys=1)), ("tile, connected", dict(SMALL, stage=6, connected=1)), ("tile, no certificate", dict(SMALL, identity=2)),
         ("CarLife, connected", dict(stage=6, connected=1, carlife=1)), ("CarLife, whose sound", dict(stage=6, connected=1, carAudio=1, carlife=1)), ("CarLife, how to connect", dict(asking=4, carlife=1)), ("CarLife, tile", dict(SMALL, stage=6, connected=1, carlife=1))]
heads = ["Starting", "Connect your phone", "Phone found", "Phone connected", "Phone connected over Wi-Fi", "This is an iPhone", "This device has no serial number", "The phone does not switch to Android Auto", "No certificate could be loaded",
         "Greeting the phone", "Securing the connection", "Waiting for the phone's consent", "Telling the phone about this screen", "Opening the channels", "Disconnected", "It did not work"]
qml = "".join(source("qml", f) for f in os.listdir(os.path.join(HERE, "qml")) if f.endswith(".qml")); signs = set(literals(re.search(r"words\[AA_SIGNS\] = \{(.*?)\}", source("src", "dim.c"), re.S).group(1)))
details = sorted(t for t in texts - set(heads) - signs if len(t) > 6 and '"%s"' % t not in qml and "%" not in t and t not in ("no answer", "no way there", "failed", "this unit's firewall does not permit it"))


def all_texts(item):
    for x in item.childItems():
        if not x.isVisible(): continue
        if x.property("paintedWidth") is not None and x.property("text"): yield x
        yield from all_texts(x)


def number(x, name): e = QQmlExpression(view.rootContext(), x, name); return e.evaluate()[0] if isinstance(e.evaluate(), tuple) else e.evaluate()
def box(x):                                            # where its letters are
    w, h, a, v = x.property("contentWidth"), x.property("contentHeight"), number(x, "horizontalAlignment"), number(x, "verticalAlignment")
    p = x.mapToScene(QPointF((x.width() - w) / 2 if a == 4 else 0, (x.height() - h) / 2 if v == 128 else 0)); return p.x(), p.y(), p.x() + w, p.y() + h


def wrong(w, seen):
    """what is not as it should be on the page that shows"""
    bad, known, boxes = [], set(w.values()) | {"„Wi-Fi“"}, []
    for x in all_texts(root):
        t = str(x.property("text")); b = box(x); seen.add(t); up = x.parentItem()
        if t not in known and re.search(r"[A-Za-z]{2}", t) and t not in ("Wi-Fi", "DPI", "Android Auto", "480p", "720p", "1080p", "Android Auto+", "Android Auto+ 1") and not any(re.fullmatch(re.escape(k).replace("%d", r"\d+"), t) for k in known if "%d" in k) \
           and not all(p in known for p in t.split("\n\n")): bad.append("English: " + t)
        c = up
        while c is not None and c.property("radius") != 24: c = c.parentItem()
        if c is not None and c.height() > 100 and b[3] > c.mapToScene(QPointF(0, c.height())).y() - 12: bad.append("too near the lower edge of its card, by %d: %s" % (b[3] - c.mapToScene(QPointF(0, c.height())).y() + 12, t))
        if x.property("truncated"): bad.append("cut off: " + t)
        if b[0] < root.property("safeX") + 8 or b[2] > root.property("safeX") + root.property("safeWidth") - 8 or b[3] > root.property("safeY") + root.property("safeHeight"): bad.append("outside: " + t)
        if up.property("radius") is None and up.property("spacing") is None and up.width() < 200 or up.property("radius") is not None and up.height() < 100 and abs(x.x() + x.width() / 2 - up.width() / 2) < 2:      # in a button, a choice or a step of the bar
            if b[2] - b[0] > up.width() - (4 if up.width() < 100 else 12): bad.append("too long for its place, by %d: %s" % (b[2] - b[0] - up.width() + (4 if up.width() < 100 else 12), t))
        for s in up.childItems() + (up.parentItem().childItems() if up.parentItem() else []):       # a name ends before the values or the track to its right
            if s not in (x, up) and s.isVisible() and s.property("text") is None and 270 <= s.mapToScene(QPointF(0, 0)).x() - root.property("safeX") and s.width() >= 300 and s.height() < 120:
                p = s.mapToScene(QPointF(0, 0))
                if b[0] < p.x() < b[2] + 8 and p.y() < (b[1] + b[3]) / 2 < p.y() + s.height(): bad.append("runs into what is right of it, by %d: %s" % (b[2] + 8 - p.x(), t))
        boxes.append((b, t, x))
    front = root.property("asking") or root.property("advanced")
    for i, (a, t, x) in enumerate(boxes):
        for b, u, y in boxes[i + 1:]:
            if not front and min(a[2], b[2]) - max(a[0], b[0]) > 1 and min(a[3], b[3]) - max(a[1], b[1]) > 4: bad.append("over each other: %s / %s" % (t, u))
    return bad


def put(**k):
    keys = root.findChild(QObject, "sizeKeys"); keys.setProperty("visible", False)
    for n, v in dict(PLAIN, **k).items():
        if n != "keys": assert root.setProperty(n, v), n
    root.setProperty("asking", k.get("asking", 0)); root.setProperty("advanced", k.get("advanced", False))
    if k.get("keys"): keys.setProperty("visible", True)
    loop = QEventLoop(); QTimer.singleShot(20, loop.quit); loop.exec(); return view.grabWindow()


for lang, w in said.items():
    root.setProperty("wording", "".join("%s\n%s\n" % p for p in w.items())); seen, bad = set(), {}
    for name, k in LOOKS:
        im = put(**k); im.save(os.path.join(OUT, "%s-%s.png" % (lang, re.sub(r"\W+", "-", name)))); b = wrong(w, seen)
        if name == "size keys": b = [x for x in b if not x.startswith("over each other")]      # the page is still behind it
        if b: bad[name] = b
    for i in range(max(len(heads), len(details))):      # what the app says while it connects, on the page and on the tile
        h, d = heads[i % len(heads)], details[i % len(details)]
        for where in (FULL, SMALL):
            put(**dict(where, head=w.get(h, h), detail=w.get(d, d), stage=0)); b = wrong(w, seen)
            if b: bad.setdefault("while it connects", []).extend(b)
    check("%s: on every page each text is translated, whole and in its place" % lang, not bad, "\n      ".join("%s: %s" % (n, x) for n, b in bad.items() for x in sorted(set(b))))
    there = set(w[t] for t in texts if '"%s"' % t in qml and t in w); check("%s: and every text of the pages was seen" % lang, all(any(v == s or v in s or "%d" in v for s in seen) for v in there), [v for v in there if v not in seen])
root.setProperty("wording", ""); put(leaf=1); check("without a language the pages are in English", {"Settings", "Theme", "Advanced"} <= {str(x.property("text")) for x in all_texts(root)})
print("FAILED: %s" % fails if fails else "all passed"); sys.exit(1 if fails else 0)
