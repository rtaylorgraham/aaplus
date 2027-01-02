#!/usr/bin/env python3
"""The page (qml/), loaded with the PC's Qt 6: that it is valid, that its buttons and fingers say the right thing, and pictures of it
in build/page/. The unit's Qt is 5.1, so everything the page uses is also looked up in a list of what was there in Qt Quick 2.0."""
import os
import re
import sys
sys.stdout.reconfigure(encoding="utf-8", errors="replace")
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ.setdefault("QT_QUICK_BACKEND", "software")
from PySide6.QtCore import QEventLoop, QPoint, QPointF, Qt, QTimer, QUrl  # noqa: E402
from PySide6.QtGui import QColor, QFont, QFontDatabase, QGuiApplication, QPointingDevice  # noqa: E402
from PySide6.QtQuick import QQuickView  # noqa: E402
from PySide6.QtTest import QTest  # noqa: E402

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(HERE, "build", "page")
os.makedirs(OUT, exist_ok=True)
fails = []


def check(what, ok, detail=""):
    print(("ok    " if ok else "FAIL  ") + what + ("" if ok else "  -> %s" % (detail,)))
    if not ok: fails.append(what)


QML = {f: open(os.path.join(HERE, "qml", f), encoding="utf-8").read() for f in sorted(os.listdir(os.path.join(HERE, "qml"))) if f.endswith(".qml")}
text = re.sub(r"//.*", "", "\n".join(QML.values()))
own = {f[:-4] for f in QML}
used = set(re.findall(r"(?:^|[;{(\s])([A-Z]\w+)(?: on \w+)? \{", text))
check("only elements of Qt Quick 2.0: %s" % sorted(used), used <= {"Item", "Rectangle", "Text", "Image", "Column", "Row", "Repeater", "MouseArea", "MultiPointTouchArea", "SequentialAnimation", "NumberAnimation", "Behavior", "Gradient", "GradientStop"} | own, used)
check("one import, version 2.0", set(re.findall(r"^import .*", text, re.M)) == {"import QtQuick 2.0"})
LACKING = re.compile(r"\bdrag\s*[.{]|\bDrag\b|\bDropArea\b|import QtQuick 2\.[1-9]|import Qt(?!Quick 2\.0)|\bCanvas\b|\bmipmap\b"
                     r"|\b(left|right|top|bottom)?[pP]adding:|=>|`|\blet\s+\w+\s*=|\bconst\s+\w"
                     r"|\.(includes|startsWith|endsWith|repeat|padStart|padEnd|find|findIndex|fill|entries|values)\("
                     r"|Object\.(assign|values|entries)|Number\.is|Math\.(sign|trunc|log10|hypot)|\bfor\s*\([^;)]* of |onPressed: \(")
for f, s in QML.items(): check("nothing the unit's Qt lacks: " + f, not LACKING.search(re.sub(r"//.*", "", s)), LACKING.search(re.sub(r"//.*", "", s)))
sizes = [int(n) for n in re.findall(r"font\.pixelSize: (\d+)", QML["main.qml"].split("-- the last lines of the log --")[0])]
check("no text under 20 px", min(sizes) >= 20, sizes)
cpp = open(os.path.join(HERE, "src", "shell.cpp"), encoding="utf-8").read()
set_by_program = set(re.findall(r'\bset\("(\w+)"', cpp))
declared = set(re.findall(r"^    property \w+ (\w+)", QML["main.qml"], re.M))
check("the page has every property the program sets", set_by_program <= declared, set_by_program - declared)
pics = set(re.findall(r'"icons/([\w-]+\.png)"', text)) | {n + ".png" for n in ("home", "settings", "log", "previous", "next", "play", "pause", "full")} | {"sign%d.png" % i for i in range(1, 17)}
check("every picture is there", pics <= set(os.listdir(os.path.join(HERE, "qml", "icons"))), pics - set(os.listdir(os.path.join(HERE, "qml", "icons"))))

app = QGuiApplication([])
for f in ("C:/Windows/Fonts/segoeui.ttf",):
    if os.path.exists(f): QFontDatabase.addApplicationFont(f)
app.setFont(QFont("Segoe UI"))
view = QQuickView()
warnings = []
view.engine().warnings.connect(lambda ws: warnings.extend(w.toString() for w in ws))
view.setResizeMode(QQuickView.SizeRootObjectToView)
view.setColor(QColor("#304050"))
view.resize(768, 1024)
view.setSource(QUrl.fromLocalFile(os.path.join(HERE, "qml", "main.qml")))
root = view.rootObject()
check("it loads", root is not None, [e.toString() for e in view.errors()])
commands, fingers, full = [], [], []
root.command.connect(lambda a, b: commands.append((a, b)))
root.finger.connect(lambda *a: fingers.append(a))
root.fullScreenAsked.connect(lambda: full.append(1))
view.show()


def put(**k):
    for n, v in k.items(): assert root.setProperty(n, v), n


def shot(name):
    loop = QEventLoop(); QTimer.singleShot(120, loop.quit); loop.exec()
    im = view.grabWindow(); im.save(os.path.join(OUT, name + ".png")); return im


FULL = dict(safeX=10, safeY=56, safeWidth=748, safeHeight=856, freeY=56, layoutState=4, viewX=10, viewY=56, viewWidth=748, viewHeight=856)
SMALL = dict(safeX=8, safeY=320, safeWidth=748, safeHeight=576, freeY=499, layoutState=3, viewX=8, viewY=499, viewWidth=748, viewHeight=397, knobSize=66, knobY=816, fullX=684, gearX=612, barHeight=80, barX=600)
ROUND = dict(SMALL, knobSize=76, knobY=511, fullX=668, gearX=580, barHeight=0)      # the phone's bar is not at the lower edge
lines = "\n".join("[aa] stage: TLS handshake, line %d of the log with some words in it that make it long enough to wrap around" % i for i in range(24))
put(version="0.1.0", head="Connect your phone", detail="Plug it in (if it is, take it out and put it in again), or put the car on the phone's Wi-Fi hotspot.", lines=lines, identity=3, **FULL)
shot("0-no-certificate")
put(identity=2); shot("0-bad-certificate")
put(identity=1, stockApp=1); shot("1-waiting")


def tap(x, y): QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, QPoint(x, y))


def find(label, item=None):
    """the middle of a text on the page"""
    if item is None: view.grabWindow()                 # a row gets its place when it is drawn
    item = item or root
    for c in item.childItems():
        if not c.isVisible(): continue
        if c.property("text") == label:
            p = c.mapToScene(QPointF(c.width() / 2, c.height() / 2)); return int(p.x()), int(p.y())
        r = find(label, c)
        if r: return r


def leaf(n): tap(10 + 748 * (2 * n + 1) // 6, 56 + 856 - 50); return root.property("leaf")


check("the bar opens the settings", leaf(1) == 1); shot("2-settings")
from PySide6.QtCore import QObject  # noqa: E402
rows = root.findChild(QObject, "settings"); low = rows.mapToScene(QPointF(0, rows.height())).y(); check("all of them are above the bar", low <= 56 + 856 - 100, low)

def rows_of(name): o = root.findChild(QObject, name); view.grabWindow(); return o.mapToScene(QPointF(0, o.height())).y()
def side(n): tap(*find(("Center screen", "Driver display")[n])); return root.property("side")
check("two pages, each with the name of its display; the center screen first", root.property("side") == 0 and all(find(n) for n in ("Center screen", "Driver display", "Theme", "Resolution", "Full screen")) and not any(find(n) for n in ("Map", "Music")))
check("the other one has what the driver display shows, and nothing of the first", side(1) == 1 and all(find(n) for n in ("Map", "Music")) and not any(find(n) for n in ("Theme", "Resolution", "Full screen", "Roundabouts", "Live map")))
check("and back", side(0) == 0 and find("Theme") is not None)
# the advanced screen, over a button on the settings
tap(*find("Advanced")); check("the advanced button opens the advanced screen", root.property("advanced") is True)
_step = root.findChild(QObject, "picturesAhead")
_c = _step.mapToScene(QPointF(_step.width() - 50, _step.height() / 2)); commands.clear(); tap(int(_c.x()), int(_c.y()))
check("frames ahead + sends command 17, one more than the default", commands == [(17, 5)], commands)
def _item(label, item=None):
    for c in (item or root).childItems():
        if not c.isVisible(): continue
        if c.property("text") == label: return c
        r = _item(label, c)
        if r: return r
def _whole_would(text):                              # the check itself: the long name that was cut off before is found to be too long
    c = _item("Voice channel"); c.setProperty("text", text); r = _whole(text); c.setProperty("text", "Voice channel"); return r
def _whole(label):                                    # the name of a choice ends before the values to its right begin
    c = _item(label); view.grabWindow()
    frames = [s for s in c.parentItem().childItems() if s is not c and s.width() >= 300]
    return bool(frames) and c.x() + c.property("contentWidth") + 8 <= min(s.x() for s in frames)
commands.clear(); _v = root.findChild(QObject, "voiceSource"); QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, _v.mapToScene(QPointF(_v.property("width") - 16 - 480 * 25 / 100, _v.property("height") / 2)).toPoint()); check("the voice channel: the car's own sends command 22", commands == [(22, 1)], commands); check("the position is the phone's as it comes", root.property("carPosition") == 0); commands.clear(); tap(*find("Car")); check("the position from the car: command 28", commands == [(28, 1)], commands)
_t = root.findChild(QObject, "voiceVolumeTrack"); _at = lambda pc: _t.mapToScene(QPointF(_t.width() * pc / 100, _t.height() / 2)).toPoint(); _said = lambda: root.findChild(QObject, "voiceVolumeValue").property("text")
check("the voice volume: 175% as it comes", _said() == "175%", _said()); commands.clear(); QTest.mousePress(view, Qt.LeftButton, Qt.NoModifier, _at(20)); QTest.mouseMove(view, _at(60)); a = _said(); QTest.mouseRelease(view, Qt.LeftButton, Qt.NoModifier, _at(60))
check("the voice volume: a slide to 200%, in steps of five", a == "200%" and commands == [(23, 200)], (a, commands)); root.setProperty("voiceVolume", 200); check("and it stays", _said() == "200%")
commands.clear(); QTest.mousePress(view, Qt.LeftButton, Qt.NoModifier, _at(50)); QTest.mouseMove(view, _at(100) + QPoint(60, 0)); QTest.mouseRelease(view, Qt.LeftButton, Qt.NoModifier, _at(100) + QPoint(60, 0)); check("no further than 300%", commands == [(23, 300)], commands); root.setProperty("voiceVolume", 100)
_k = lambda: root.findChild(QObject, "keepRadio"); _kp = lambda pc: _k().mapToScene(QPointF(_k().property("width") - 16 - 480 * (100 - pc) / 100, _k().property("height") / 2)).toPoint()
check("keep the radio on: off, as it comes", root.property("keepRadio") == 0 and _k().property("texts") is not None); commands.clear(); QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, _kp(50)); root.setProperty("keepRadio", 1); QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, _kp(90)); root.setProperty("keepRadio", 2); QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, _kp(10)); check("on, as the car's own Android Auto, and off again: command 35", commands == [(35, 1), (35, 2), (35, 0)], commands)
_r = root.findChild(QObject, "radioButton"); _rp = lambda pc: _r.mapToScene(QPointF(_r.property("width") - 16 - 480 * (100 - pc) / 100, _r.property("height") / 2)).toPoint(); commands.clear(); check("a button for it on the small view: off, as it comes", _r.isVisible() and root.property("radioButton") == 0 and _whole("Radio button"))
QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, _rp(75)); root.setProperty("radioButton", 1); QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, _rp(25)); check("on, and off again: command 44", commands == [(44, 1), (44, 0)], commands); root.setProperty("radioButton", 0)
root.setProperty("keepRadio", 0); check("where the radio stops there is nothing to switch to", not _r.isVisible())
_m = root.findChild(QObject, "micClaim"); commands.clear(); QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, _m.mapToScene(QPointF(_m.property("width") - 16 - 480 * 0.25, _m.property("height") / 2)).toPoint()); check("the car's own microphone channel: its own command", commands == [(37, 1)], commands)
put(voiceSource=1, voiceLater=1); check("the car's own source for directions, chosen while the app runs: the page says when it begins, and it fits the button", find("At next start") is not None and _item("At next start").property("contentWidth") + 16 <= _item("At next start").parentItem().width(), (_item("At next start") and (_item("At next start").property("contentWidth"), _item("At next start").parentItem().width()))); put(voiceSource=0); later = find("At next start"); put(voiceLater=0); check("and nothing of it otherwise", later is None)
root.setProperty("oldUnit30", 1); check("an IHU 3.0 does not have it", find("Mic channel") is None and find("Car audio") is None and find("Voice channel") is None); root.setProperty("oldUnit30", 0)
check("the names on the advanced screen are whole", all(_whole(n) for n in ("Voice channel", "Car audio", "Mic channel")) and not _whole_would("Voice on its own volume"))
low = lambda: rows_of("advancedRows"); check("the advanced screen fits, and the roundabouts are there; no live map without the map", low() <= 56 + 856 and find("Roundabouts") is not None and find("Live map") is None and find("Turn by turn") is None, low()); shot("2-advanced")
tap(*find("Back")); check("back closes the advanced screen", root.property("advanced") is False)

for label, want in (("1080p", (3, 1080)), ("60", (4, 60)), ("Dark", (6, 2))):
    commands.clear(); at = find(label)
    if at: tap(*at)
    check("the button \"%s\"" % label, commands == [want], (at, commands))
ask = lambda: root.property("asking")
commands.clear(); tap(*find("Large")); check("another size, no phone there: no question", commands == [(5, 125)] and ask() == 0, (commands, ask())); put(size=125)
commands.clear(); tap(*find("Large")); check("the same again: nothing", not commands and ask() == 0, commands)
tap(*find("DPI")); shot("2-settings-dpi"); check("the size in dpi starts where it is", ask() == 1 and root.property("dpiNew") == 168 and not commands, root.property("dpiNew"))
for label in ("-10", "-1", "+1", "+10", "+10"): tap(*find(label))
check("up and down", root.property("dpiNew") == 178, root.property("dpiNew"))
tap(10 + 374, 56 + 20); check("a tap beside it closes it, nothing is changed", ask() == 0 and not commands, commands)
tap(*find("DPI"))
for i in range(30): tap(*find("+10"))
check("not above 400", root.property("dpiNew") == 400)
for i in range(40): tap(*find("-10"))
check("not below 60", root.property("dpiNew") == 60); tap(*find("+10")); tap(384, 484); check("a tap on it does not close it", ask() == 1)
tap(*find("Use this size")); check("used", commands == [(15, 70)] and ask() == 0, commands); put(dpi=70); check("and shown", find("70 dpi") is not None)
put(connected=1); commands.clear(); tap(*find("Normal")); shot("2-settings-reconnect"); check("with a phone: the question", commands == [(5, 100)] and ask() == 2 and find("Reconnect the phone?") is not None, (commands, ask()))
tap(*find("Later")); check("later: nothing more", commands == [(5, 100)] and ask() == 0 and root.property("leaf") == 1, commands); put(dpi=0, size=100)
commands.clear(); tap(*find("DPI")); tap(*find("+1")); tap(*find("Use this size")); check("after the dpi too", commands == [(15, 135)] and ask() == 2, commands)
put(pages=1); commands.clear(); tap(*find("Reconnect")); check("now: connected anew, and the pages make room for the picture", commands == [(1, 0), (13, 0)] and ask() == 0 and root.property("leaf") == 0, commands)
put(pages=0, connected=0); check("the settings again", leaf(1) == 1)
commands.clear(); tap(*find("Portrait")); check("an upright picture", commands == [(3, 1280)], commands); put(resolution=1280); shot("2-settings-portrait"); commands.clear(); tap(*find("Portrait")); check("it is the one that is used", not commands, commands)
was = {k: root.property(k) for k in ("sign", "guiding", "turn", "stage", "projecting", "pages")}
signs = lambda: [o.property("visible") for n in ("turnSign", "bannerSign") for o in root.findChildren(QObject, n)]
put(guiding=1, turn="Side Street", stage=6, sign=2, **SMALL); view.grabWindow(); some = any(signs()); shot("3-turn-named"); put(sign=0); view.grabWindow(); none = not any(signs()); shot("3-turn-unnamed"); check("a turn that the phone does not name has no arrow, others have", some and none, (some, none)); put(**was); put(**FULL); leaf(1)
put(oldUnit=1); check("which an IHU 3.0 is not offered", find("Portrait") is None and find("1080p") is not None); put(oldUnit=0)
put(fixedPicture=1); check("a unit that shows one size at 30 whatever is chosen: 720p and 1080p are offered, no FPS", find("Resolution") and find("720p") and find("1080p") and not any(find(n) for n in ("480p", "Portrait", "FPS")) and all(find(n) for n in ("Theme", "Size", "Full screen"))); shot("2-settings-3.0"); put(resolution=1080); commands.clear(); tap(*find("1080p")); same = not commands; tap(*find("720p")); check("the other of them, chosen", same and commands == [(3, 720)], commands); put(fixedPicture=0)
put(resolution=720, fps=30, connected=1); commands.clear(); tap(*find("480p")); check("another resolution, with a phone: the question", commands == [(3, 480)] and ask() == 2, (commands, ask())); tap(*find("Later"))
commands.clear(); tap(*find("60")); check("other FPS too", commands == [(4, 60)] and ask() == 2, (commands, ask())); tap(*find("Later"))
commands.clear(); tap(*find("720p")); tap(*find("30")); check("what is used already: nothing", not commands and ask() == 0, (commands, ask())); put(connected=0)


def flip(name): view.grabWindow(); f = root.findChild(QObject, name); c = f.mapToScene(QPointF(f.width() - 60, f.height() / 2)); tap(int(c.x()), int(c.y()))


def hint(name): f = root.findChild(QObject, name + "Hint"); return "" if f.property("truncated") or not f.isVisible() else f.property("text")


check("Wi-Fi's switch is hidden", find("Wi-Fi") is None); put(wireless=0); find("Wi-Fi"); shot("2-settings-cable"); check("but it is there for who has cable only", hint("wifi") == "Cable only", hint("wifi"))
commands.clear(); flip("wifi"); put(wireless=1); check("and brings it back", commands == [(8, 1)] and find("Wi-Fi") is None, commands)
check("the microphone's switch is hidden", find("Microphone") is None); put(mic=0); shot("2-settings-microphone")
rows = root.findChild(QObject, "settings"); low = rows.mapToScene(QPointF(0, rows.height())).y(); check("but it is there for who had it off, and all fits", find("Microphone") is not None and low <= 56 + 856 - 100, low)
commands.clear(); flip("microphone"); put(mic=1); check("and brings it back", commands == [(7, 1)] and find("Microphone") is None, commands)
side(1); check("what the maps need is said in full", "application to Map" in hint("maps"), hint("maps"))
flip_maps = lambda: flip("maps")
put(connected=0, map=0, display=1); commands.clear(); flip_maps(); check("one switch for the maps on the driver display", commands == [(12, 3)] and ask() == 0, (commands, ask()))
put(connected=1); commands.clear(); flip_maps(); check("with a phone: connect it anew?", commands == [(12, 3)] and ask() == 2, (commands, ask())); root.setProperty("asking", 0)
put(map=3, display=2); commands.clear(); shot("2-settings-maps"); flip_maps(); check("off: at once, no question", commands == [(12, 0)] and ask() == 0, (commands, ask()))
put(map=3)
def along(name, k): o = root.findChild(QObject, name + "Track"); c = o.mapToScene(QPointF(o.width() * k / 100, o.height() / 2)); return QPoint(round(c.x()), round(c.y()))
told = lambda: root.findChild(QObject, "transparencyValue").property("text")
check("no transparency of a turn card while the turns are the app's: there is no card of ours", find("Transparency") is None); put(turnCard=0); view.grabWindow()
check("the turn card's transparency, where the map is on and the turns are ours", find("Transparency") is not None and told() == "20%" and hint("transparency") != "", told())
commands.clear(); QTest.mousePress(view, Qt.LeftButton, Qt.NoModifier, along("transparency", 20)); QTest.mouseMove(view, along("transparency", 60)); a = told(); shot("2-settings-transparency"); n = len(commands); QTest.mouseRelease(view, Qt.LeftButton, Qt.NoModifier, along("transparency", 60))
check("it follows the finger, and is told once at the end", a == "60%" and n == 0 and commands == [(16, 60)], (a, commands)); put(transparency=60); check("and stays there", told() == "60%")
commands.clear(); [(QTest.mousePress(view, Qt.LeftButton, Qt.NoModifier, along("transparency", 50)), QTest.mouseMove(view, along("transparency", k) + QPoint(d, 0)), QTest.mouseRelease(view, Qt.LeftButton, Qt.NoModifier, along("transparency", k) + QPoint(d, 0))) for k, d in ((0, -80), (100, 60))]
check("from 0 to 100, and no further", commands == [(16, 0), (16, 100)], commands); put(transparency=20, turnCard=1)
rows = root.findChild(QObject, "settings"); low = lambda: rows.mapToScene(QPointF(0, rows.height())).y(); view.grabWindow(); a = low(); put(mic=0); shot("2-settings-all"); b = low(); put(mic=1); check("with every card there is, the page still fits", max(a, b) <= 56 + 856 - 100, (a, b))
put(mapSong=0, connected=1); commands.clear(); check("music on the map is a switch", find("Music") is not None and hint("song") != "", hint("song")); flip("song"); check("it is there at once: no question of a new connection", commands == [(26, 1)] and ask() == 0, (commands, ask()))
root.setProperty("asking", 0); put(mapSong=1); commands.clear(); shot("2-settings-song"); flip("song"); check("and off again", commands == [(26, 0)], commands); root.setProperty("asking", 0); put(mapSong=0)
put(map=0); check("without the map they are not there", find("Transparency") is None and find("Turn by turn") is None and find("Map zoom") is None); put(map=3)
_near = lambda: root.findChild(QObject, "mapZoomValue").property("text"); put(connected=1); root.setProperty("asking", 0); commands.clear(); view.grabWindow(); check("the live map's zoom is 100% as it comes", find("Map zoom") is not None and _near() == "100%", _near())
_h = root.findChild(QObject, "mapZoomHint"); _c = _h.parentItem(); check("its name and hint end before the track", _c.mapToScene(QPointF(_c.width(), 0)).x() + 8 <= root.findChild(QObject, "mapZoomTrack").mapToScene(QPointF(0, 0)).x() and _h.property("text") != "")
QTest.mousePress(view, Qt.LeftButton, Qt.NoModifier, along("mapZoom", 36)); QTest.mouseMove(view, along("mapZoom", 0)); a = _near(); n = len(commands); QTest.mouseRelease(view, Qt.LeftButton, Qt.NoModifier, along("mapZoom", 0)); check("it goes down to 60%, is told once when the finger goes, and then the phone is to be connected anew", (a, n) == ("60%", 0) and commands == [(30, 60)] and ask() == 2, (a, n, commands, ask()))
root.setProperty("asking", 0); commands.clear(); put(mapTouch=1); view.grabWindow(); check("the test has two buttons in its place", find("Map zoom") is None and find("Map zoom (test)") is not None); shot("2-settings-pinch"); tap(*find("+")); tap(*find("\u2212")); check("nearer and farther: told at once, no question", commands == [(31, 1), (31, 0)] and ask() == 0, commands); put(mapTouch=0, connected=0); commands.clear()
put(mapView=0); check("the car shows something else, as far as we know: how to change that", "in the car" in hint("maps"), hint("maps")); shot("2-settings-other-view")
put(mapView=2); check("it shows the map: as ever", hint("maps") == "Set the driver display application to Map", hint("maps")); put(mapView=-1)
put(smallDisplay=1); check("no 12.3-inch display: said, on or off", "12.3-inch" in hint("maps"), hint("maps")); shot("2-settings-small-display"); put(smallDisplay=0)
put(mapHeld=1); check("a map that is left alone says so, and how to get it back", "off and on" in hint("maps"), hint("maps")); put(mapHeld=0)
# the map, the song, both or none
on = lambda: tuple(bool(root.findChild(QObject, n).property("now")) for n in ("maps", "song"))
def press(name): view.grabWindow(); commands.clear(); root.setProperty("asking", 0); flip(name); return list(commands), ask()
state = lambda m, s, a, room=1: put(songRoom=room, map=m, display=2, mapSong=s, songAlone=a, connected=1)
state(0, 0, 0); check("none", on() == (False, False)); r = press("song"); check("the song alone: it is asked for without the map, and the phone connected anew", r == ([(26, 1), (27, 1), (12, 3)], 2), r)
state(3, 1, 1); shot("2-driver-song"); check("the song alone: Map is off, Music is on, and nothing for a map is there", on() == (False, True) and not any(find(n) for n in ("Transparency", "Live map", "Turn by turn", "Map zoom"))); r = press("maps"); check("the map to it: at once", r == ([(27, 0)], 0), r)
state(3, 1, 0); shot("2-driver-both"); check("both", on() == (True, True)); r = press("maps"); check("the map away: all of it is the car's own again, at once", r == ([(12, 0)], 0), r)
r = press("song"); check("the song away: the map stays, and nothing is asked", r == ([(26, 0)], 0), r)
state(3, 1, 1); r = press("song"); check("the last one away: the display is the car's", r == ([(12, 0)], 0), r)
state(3, 0, 0); check("the map alone", on() == (True, False)); r = press("maps"); check("away: the car's too", r == ([(12, 0)], 0), r)
state(0, 1, 1); check("a song that was wanted beside a map that is off: neither is on", on() == (False, False)); r = press("maps"); check("the map then comes as a map", r == ([(26, 0), (27, 0), (12, 3)], 2), r)
state(3, 1, 1, 0); r = press("maps"); check("a phone that keeps no room for the song below the map: the map comes all the same, at once", r == ([(27, 0)], 0), r)
state(3, 1, 1, 0); put(mapHeld=1); view.grabWindow(); check("held after a restart: Music alone says so", "off and on" in hint("song"), hint("song")); r = press("maps"); check("and the map switched on tries again", r == ([(27, 0), (12, 3)], 0), r); put(mapHeld=0)
state(1, 0, 0); r = press("song"); check("beside the old still map: the live map and the song", r == ([(26, 1), (12, 3)], 2), r)
state(3, 0, 1); check("a file with the song alone, and no song: the map, as it is seen", on() == (True, False))
state(3, 0, 0); put(mapArea=3, mapWidth=0, mapHeight=0, connected=0, advanced=1); view.grabWindow(); _k = root.findChild(QObject, "sizeKeys"); tap(*find("Tap to enter")); a = _k.isVisible(); was_ = root.property("stage"); put(stage=6, projecting=1, videoBad=0, pages=0); view.grabWindow(); b = _k.isVisible(); put(projecting=0, stage=was_); view.grabWindow()
check("the phone's picture comes while a size is typed: the keys go, and do not come back", a and not b and not _k.isVisible(), (a, b, _k.isVisible())); leaf(1); side(1)
put(mapArea=3, advanced=1); view.grabWindow(); tap(*find("Tap to enter")); a = _k.isVisible(); put(layoutState=3); b = _k.isVisible(); put(layoutState=4); view.grabWindow(); check("the home button while a size is typed: no keys over the small view", a and not b and not _k.isVisible(), (a, b)); put(mapArea=0, advanced=0)
state(3, 0, 1); r = press("song"); check("and Music there: both", r == ([(27, 0), (26, 1)], 0), r)
state(0, 0, 0); put(oldUnit=1); r = press("song"); check("an IHU 3.0: the warning first for the song too", r == ([], 3), r); tap(*find("Turn on anyway")); check("then the song alone", commands == [(26, 1), (27, 1), (12, 3)] and ask() == 2, commands)
state(3, 0, 0, 0); r = press("song"); check("an IHU 3.0, Music on beside a map that the phone was not told to draw higher: at once, and connect it anew?", r == ([(26, 1)], 2), r); shot("2-driver-song-later")
state(3, 0, 0, 1); r = press("song"); check("a phone that was told: at once, and nothing is asked", r == ([(26, 1)], 0), r)
state(3, 0, 0, -1); r = press("song"); check("no room for a song at all: nothing is asked, as it would not help", r == ([(26, 1)], 0), r)
state(3, 0, 0, 0); put(mapHeld=1); r = press("song"); check("a map that is left alone: the same", r == ([(26, 1)], 0), r); put(mapHeld=0)
state(3, 0, 0, 0); put(connected=0); r = press("song"); check("no phone: nothing is asked", r == ([(26, 1)], 0), r)
state(3, 0, 0, 0); put(oldUnit=0); r = press("song"); check("a 3.2: as before", r == ([(26, 1)], 0), r); put(oldUnit=1)
state(3, 1, 1); commands.clear(); view.grabWindow(); shot("2-driver-song-background"); there = find("Cover") is not None; tap(*find("Cover")); check("the song alone: what it stands on is a choice, at once", there and commands == [(41, 1)] and ask() == 0, commands)
state(3, 1, 0); view.grabWindow(); check("not with the map", find("Cover") is None)
state(3, 1, 0); press("song"); state(3, 0, 0); check("music off, the phone still keeps its place: nothing is asked", ask() == 0, ask()); root.setProperty("asking", 0)
state(3, 0, 0); put(oldUnit=0, smallDisplay=1); check("no 12.3-inch display: no song on it either", find("Music") is None); put(smallDisplay=0, connected=0); root.setProperty("asking", 0)
check("turn by turn is the app's as it comes", root.property("turnCard") == 1 and root.property("turnPictures") == 1); commands.clear(); tap(*find("Ours")); check("turn by turn, ours: command 25", commands == [(25, 0)], commands)
root.setProperty("advanced", True); view.grabWindow(); commands.clear(); tap(*find("Drawn here")); check("roundabouts drawn here: command 24", commands == [(24, 0)], commands)
_live = root.findChild(QObject, "liveMap"); _keys = root.findChild(QObject, "sizeKeys")
check("the live map as it comes: no field for a size", root.findChild(QObject, "mapSize").isVisible() is False)
commands.clear(); tap(*find("Full")); tap(*find("Custom")); check("Full and Custom send command 18", commands == [(18, 2), (18, 3)], commands); root.setProperty("mapArea", 3)
tap(*find("Tap to enter")); check("with Custom: a tap on the field brings the keys, over the page", _keys.isVisible())
def keys(text):
    for d in text: tap(*find(d, _keys))
typed = lambda: (_keys.property("wide"), _keys.property("high"), _keys.property("field"))
commands.clear(); keys("2400"); tap(*find("Save", _keys)); check("the keys write the width; a width alone is not saved", typed() == ("2400", "", 1) and _keys.isVisible() and not commands, (typed(), commands))
keys("9"); check("four digits at most", typed()[0] == "2400")
tap(*find("Height", _keys)); keys("070"); check("a tap on the other field, and they write the height; no nought in front", typed() == ("2400", "70", 2) and _keys.property("h") == 0, typed())
keys("09"); tap(*find("Del", _keys)); check("the last one away", typed()[1] == "700" and (_keys.property("w"), _keys.property("h")) == (2400, 700), typed())
tap(*find("Next", _keys)); a_ = typed()[2]; tap(*find("Next", _keys)); check("Next goes to the other field and back", (a_, typed()[2]) == (1, 2)); shot("2-size-keys")
tap(*find("Save", _keys)); check("Save sends the width and the height", commands == [(19, 2400), (20, 700)] and not _keys.isVisible(), commands)
root.setProperty("mapWidth", 2400); root.setProperty("mapHeight", 700); check("and the field shows it", find("2400 \u00d7 700") is not None)
tap(*find("2400 \u00d7 700")); check("opened again it begins with what is there", typed() == ("2400", "700", 1)); commands.clear(); tap(*find("Cancel", _keys)); check("Cancel sends nothing", not commands and not _keys.isVisible())
root.setProperty("keepRadio", 2); view.grabWindow(); low = rows_of("advancedRows"); check("with all of it, the advanced screen fits", find("Live map") is not None and low <= 56 + 856, low); shot("2-advanced-all"); check("the names there are whole", all(_whole(n) for n in ("Live map", "Roundabouts", "Radio button"))); root.setProperty("advanced", False); root.setProperty("keepRadio", 0)
put(mapSong=1); low = rows_of("driverRows"); check("with all of it, the driver display's page fits above the bar", low <= 56 + 856 - 100, low); shot("2-driver-all"); put(mapSong=0)
check("their names are whole", all(_whole(n) for n in ("Turn by turn",)))
check("the head-up display is off as it comes", root.property("hudGuidance") == 0); commands.clear(); tap(*find("Head-up display")); r = list(commands); commands.clear(); check("switched on: command 29", r == [(29, 1)], r)
c = root.property("turnCard"); root.setProperty("turnCard", 0); put(mapSong=1); low = rows_of("driverRows"); check("and with our turn card and its transparency the page fits too", find("Transparency") is not None and low <= 56 + 856 - 100 - 8, low); shot("2-driver-ours"); root.setProperty("turnCard", c); put(mapSong=0)
root.setProperty("mapArea", 0); root.setProperty("mapWidth", 0); root.setProperty("mapHeight", 0); shot("2-driver")
root.setProperty("advanced", True); put(oldUnit30=1); root.setProperty("advanced", True); view.grabWindow(); low = rows_of("advancedRows"); check("an IHU 3.0: Off and Smooth, and the page fits", find("Live map") is not None and _whole("Map motion") and find("Smooth") and low <= 56 + 856, low)
root.setProperty("asking", 0); commands.clear(); put(connected=1, mapSmooth=0); tap(*find("Smooth")); check("picked: command 32, and the phone is to be connected anew", commands == [(32, 1)] and ask() == 2, (commands, ask())); root.setProperty("asking", 0)
put(mapSmooth=1); commands.clear(); tap(*find("Smooth")); check("picked again: nothing", not commands and ask() == 0, (commands, ask())); shot("2-advanced-3.0"); put(connected=0, oldUnit30=0); check("no such choice but on an IHU 3.0", find("Map motion") is None); root.setProperty("advanced", False)
put(map=0, oldUnit=1, connected=1); view.grabWindow(); commands.clear(); flip_maps(); shot("2-settings-weak"); check("an IHU 3.0: a warning first", not commands and ask() == 3 and find("This head unit lacks power") is not None, (commands, ask()))
tap(*find("Cancel")); check("cancelled: it stays off", not commands and ask() == 0, commands)
flip_maps(); tap(*find("Turn on anyway")); check("confirmed: on, and then the question about the phone", commands == [(12, 3)] and ask() == 2, (commands, ask()))
root.setProperty("asking", 0); put(oldUnit=0, map=0, display=2, connected=0)
side(0); commands.clear(); flip("fullScreen"); check("the switch for full screen by itself", commands == [(14, 0)], commands)
check("and the log", leaf(2) == 2); shot("3-log")
check("and home", leaf(0) == 0)
commands.clear(); at = find("Try again"); tap(*at) if at else 0; check("the button \"Try again\"", commands == [(1, 0)], commands)
put(connected=1); put(stage=1); put(stage=3, head="Waiting for the phone's consent"); shot("4-connecting")
put(stage=8, head="It did not work", detail="The phone did not accept the certificate from your USB stick. The log has its answer."); shot("5-failed")
put(detail="The phone does not answer. In its Android Auto settings, menu: Stop head unit server, then Start head unit server. Then press Try again."); shot("5-silent")
# The distance and the exit share a line. Beside the sign on the tile there are only 428 pixels for both.
for layout, name in ((SMALL, "tile"), (FULL, "full screen")):
    for distance in ("60 m, 第 2 個出口", "10.2 km, 第 10 個出口"):
        put(stage=6, guiding=1, sign=13, distance=distance, **layout); view.grabWindow()
        label = _item(distance)
        check("the whole exit on the %s: %s" % (name, distance), label is not None and not label.property("truncated") and label.property("contentWidth") <= label.width())
put(stage=6, head="Android Auto", detail="", phone="A phone", guiding=1, sign=2, distance="350 m", turn="Turn left onto a street with quite a long name in the old town", songTitle="A song with a long name that does not fit", songArtist="Somebody", playing=1); shot("6-left")
commands.clear(); at = find("Back to Android Auto"); tap(*at) if at else 0; check("back to Android Auto", commands == [(2, 0)], commands)
commands.clear(); tap(10 + 748 - 24 - 16 - 126, 56 + 856 - 116 - 62); tap(10 + 748 - 24 - 16 - 42, 56 + 856 - 116 - 62); check("pause and next", commands == [(10, 85), (10, 87)], commands)
put(videoBad=2); shot("7-left-alone"); commands.clear(); at = find("Try anyway"); tap(*at) if at else 0; check("the decoder all the same", commands == [(9, 0)], commands); put(videoBad=0)
put(projecting=1); im = shot("4-projecting")
check("black under the picture, see-through outside", im.pixelColor(384, 500) == QColor("black") and im.pixelColor(384, 1000) == QColor("#304050"), im.pixelColor(384, 1000).name())
check("no text is left there", find("AAProdigy") is None)
dev = QTest.createTouchDevice()
t = QTest.touchEvent(view, dev); t.press(1, QPoint(10 + 374, 56 + 428)); t.commit()
t = QTest.touchEvent(view, dev); t.move(1, QPoint(10 + 374, 56 + 428)); t.press(2, QPoint(10, 56)); t.commit()
t = QTest.touchEvent(view, dev); t.move(1, QPoint(10 + 187, 56 + 428)); t.move(2, QPoint(10, 56)); t.commit()
t = QTest.touchEvent(view, dev); t.release(1, QPoint(10 + 187, 56 + 428)); t.move(2, QPoint(10, 56)); t.commit()
t = QTest.touchEvent(view, dev); t.release(2, QPoint(10, 56)); t.commit()
kinds = [(f[0],) + f[2:] for f in fingers]             # this Qt also tells of fingers that have not moved
check("two fingers", [k for k in kinds if k[0] < 2] == [(0, 5000, 5000), (0, 0, 0), (1, 2500, 5000), (1, 0, 0)] and set(kinds) - {(2, 5000, 5000), (2, 0, 0)} >= {(2, 2500, 5000), (3, 0, 0)}
      and {f[1] for f in fingers if f[0] == 0} == {1, 2} and all(0 <= f[2] <= 10000 and 0 <= f[3] <= 10000 for f in fingers), fingers)
fingers.clear(); put(mouseOnly=1)
QTest.mousePress(view, Qt.LeftButton, Qt.NoModifier, QPoint(384, 484)); QTest.mouseMove(view, QPoint(197, 484)); QTest.mouseRelease(view, Qt.LeftButton, Qt.NoModifier, QPoint(197, 484))
check("a mouse", [f[0] for f in fingers] == [0, 2, 3, 1] and fingers[0][2:] == (5000, 5000), fingers)
put(videoBad=1); shot("8-no-picture"); put(videoBad=0)
put(mouseOnly=1, **SMALL); im = shot("9-small")
check("small: the picture's place goes from edge to edge", all(im.pixelColor(x, y) == QColor("black") for x, y in ((9, 500), (9, 894), (382, 700), (754, 500), (598, 894))), im.pixelColor(9, 500).name())

words = lambda: tuple(root.findChild(QObject, n).property("text") for n in ("bannerFirst", "bannerSecond"))
check("above it: the next turn", words() == ("350 m", "Turn left onto a street with quite a long name in the old town") and find("350 m")[1] < 499, words())
put(distance=""); check("without a distance: what to do", words()[0].startswith("Turn left") and words()[1] == "", words()); put(distance="350 m")
from PySide6.QtGui import QImage  # noqa: E402
art = QImage(300, 300, QImage.Format_RGB32); art.fill(QColor("#c04020")); path = os.path.join(OUT, "cover0.img").replace(os.sep, "/"); art.save(path, "PNG")
put(guiding=0, cover="/" + path); im = shot("9-small-song"); check("no route: the song and its cover", words() == ("A song with a long name that does not fit", "Somebody") and im.pixelColor(8 + 80, 499 - 62).name() == "#c04020", (words(), im.pixelColor(76, 437).name()))
put(cover=""); im = shot("9-small-song-bare"); check("no cover: the app's icon", not root.findChild(QObject, "bannerCover").isVisible() and im.pixelColor(76, 437).name() != "#c04020")
put(songTitle=""); shot("9-small-name"); check("nothing to tell: the app's name", words() == ("Android Auto+", "A phone"), words())
put(songTitle="A song with a long name that does not fit", guiding=1); full_bar = root.findChild(QObject, "banner"); put(**FULL); check("not in full screen", not full_bar.isVisible()); put(**SMALL)


def press(name): g = root.findChild(QObject, name); c = g.mapToScene(QPointF(g.width() / 2, g.height() / 2)); tap(int(c.x()), int(c.y())); return int(c.x()), int(c.y())


fingers.clear(); commands.clear(); tap(8 + 374, 499 + 100); check("a finger there is the phone's, to scale", [f[0] for f in fingers if f[0] < 2] == [0, 1] and fingers[0][2:] == (5000, 2519) and not full and not commands, (fingers, full))
for kind, here, places in (("bar", SMALL, ((717, 856), (645, 856), (593, 856))), ("small", ROUND, ((706, 549), (618, 549), (530, 549)))):
    where = "in the phone's bar" if kind == "bar" else "on the picture"; put(coverFull=0, **here); full.clear(); commands.clear(); fingers.clear()
    check(where + ": these and no others", root.findChild(QObject, kind + "Full").isVisible() and not root.findChild(QObject, {"bar": "small", "small": "bar"}[kind] + "Full").isVisible())
    at = press(kind + "Full"); check(where + ": the button for full screen", full == [1] and not commands and not fingers and at == places[0], (at, full, commands)); full.clear()
    at = press(kind + "Gear"); check(where + ": the button for the settings", commands == [(13, 1)] and full == [1] and root.property("leaf") == 1 and not fingers and at == places[1], (at, commands, full))
    root.setProperty("leaf", 0); commands.clear(); put(radioButton=1); a = root.findChild(QObject, kind + "Car").isVisible(); put(radioButton=0, carAudio=1); check(where + ": no button for the car's sound without the setting, nor where it is not known", not a and not root.findChild(QObject, kind + "Car").isVisible()); put(radioButton=1)
    put(carAudio=1, **(dict(knobSize=58, fullX=692, gearX=628, carX=564, barX=552) if kind == "bar" else dict(carX=492))); shot("9-%s-car" % kind); at = press(kind + "Car"); check(where + ": the phone plays: the button brings the car's sound", commands == [(36, 2)] and at == places[2] and not fingers, (at, commands)); commands.clear(); put(carAudio=2); press(kind + "Car"); check(where + ": the car plays: it brings the phone's", commands == [(36, 1)], commands); put(carAudio=0, radioButton=0)
sign = root.findChild(QObject, "bannerFull"); a = sign.isVisible(); put(coverFull=1, **dict(SMALL, barX=678, gearX=684)); shot("9-small-cover"); c = sign.mapToScene(QPointF(0, 0))
check("the picture above opens full screen: a sign on it, where the car takes the tap, and no button for that", not a and sign.isVisible() and 8 <= c.x() and c.x() + 50 <= 168 and 320 <= c.y() and c.y() + 50 <= 480 and not root.findChild(QObject, "barFull").isVisible() and root.findChild(QObject, "barGear").isVisible(), (a, c))
put(guiding=0, songTitle="", cover=""); shot("9-small-cover-name"); put(guiding=1, songTitle="A song with a long name that does not fit"); put(**FULL); check("no sign in full screen", not sign.isVisible()); put(coverFull=0, **SMALL); put(barColour=0xE8EAED); im = shot("9-small-day"); check("the ground between them has the colour of the phone's bar, and what is there does not reach the phone", im.pixelColor(603, 819).name() == "#e8eaed"); fingers.clear(); commands.clear(); full.clear(); tap(681, 856); check("a tap between two of them is one of them", bool(full or commands) and not fingers, (full, commands, fingers)); put(barColour=0, carAudio=2)
root.setProperty("leaf", 0); full.clear(); commands.clear(); put(projecting=0); shot("9-home-both")
tap(384, 560); check("a tap without the picture asks for full screen, and for the phone's picture", full == [1] and commands == [(2, 0)], (full, commands))
g = root.findChild(QObject, "gear"); c = g.mapToScene(QPointF(g.width() / 2, g.height() / 2)); commands.clear(); tap(int(c.x()), int(c.y()))
check("the gear there opens the settings", commands == [(13, 1)] and full == [1, 1] and root.property("leaf") == 1, (commands, full))
put(pages=1, projecting=1, layoutState=4, **{k: v for k, v in FULL.items() if k != "layoutState"}); shot("2-settings-connected"); rows = root.findChild(QObject, "settings"); low = rows.mapToScene(QPointF(0, rows.height())).y()
check("over the phone's picture, above the bar", root.property("showing") is False and rows.isVisible() and low <= 56 + 856 - 100, low)
commands.clear(); fingers.clear(); tap(*find("Open Android Auto")); check("and back", commands == [(13, 0)] and not fingers, commands)
leaf(0); shot("6-pages-car"); commands.clear(); tap(*find("AA")); check("from home: the phone's sound", commands == [(36, 1)], commands); put(carAudio=1); commands.clear(); tap(*find("AA")); tap(*find("Car audio")); check("and the car's; what plays already is not asked for", commands == [(36, 2)], commands); put(carAudio=0); check("not there without the setting", find("Car audio") is None)
shot("6-pages-home"); commands.clear(); tap(*find("Back to Android Auto")); check("from home too", commands == [(13, 0)], commands)
put(pages=0); check("then it is the phone's", root.property("showing") is True and root.property("leaf") == 0)
full[:] = [1]; put(projecting=0, **SMALL)
commands.clear(); tap(8 + 748 - 28 - 210, 499 + 397 - 16 - 55); check("its previous button does not", commands == [(10, 88)] and full == [1], (commands, full))
put(songTitle=""); shot("9-home-turn"); put(guiding=0, songTitle="A song"); shot("9-home-song"); put(songTitle=""); shot("9-home-live")
put(stage=0, projecting=0, connected=0, phone="", head="Connect your phone", detail="Plug it in (if it is, take it out and put it in again), or put the car on the phone's Wi-Fi hotspot."); shot("9-home-waiting")
def says(part, item=None):
    """the text on the page with this in it"""
    for c in (item or root).childItems():
        if not c.isVisible(): continue
        if part in str(c.property("text") or ""): return c
        r = says(part, c)
        if r: return r


def fits(c): p = c.mapToScene(QPointF(0, c.property("contentHeight"))).y(); return p <= c.parentItem().mapToScene(QPointF(0, c.parentItem().height())).y()
put(**FULL); root.setProperty("asking", 4); shot("9-home-by-hand"); c = says("join the car to the phone's hotspot"); check("without a cable: what to do by hand", c and fits(c) and not says("pair the phone"))
put(byItself=1, detail="It connects by itself once the car has it in Bluetooth and gets its internet from it. Or plug it in and unlock it."); shot("9-home-by-itself"); c = says("pair the phone with the car's Bluetooth")
root.setProperty("asking", 0); commands.clear(); _f = find("Force Wi-Fi"); _f and tap(*_f); check("the button that has it tried now", _f and commands == [(34, 0)], (_f, commands)); put(connected=1); check("not while one is connected", not find("Force Wi-Fi")); put(connected=0); put(byItself=0); check("nor in a package without the service", not find("Force Wi-Fi"))
put(air=2, hotspot=""); root.setProperty("asking", 4); view.grabWindow(); c = says("It is being started"); check("the service does not run yet: said, and the button is there", c and fits(c) and find("Force Wi-Fi")); shot("9-home-air-starts"); put(leaf=1, side=0); view.grabWindow(); check("and so is the address", find("Hotspot address")); put(leaf=0)
put(air=3); root.setProperty("asking", 4); view.grabWindow(); c = says("install it again"); check("it does not start: what helps is said in full", c and fits(c) and find("Force Wi-Fi")); shot("9-home-air-fails"); put(air=0, byItself=1)
put(detail="Trying without a cable: the car's hotspot goes on, and the phone is asked over Bluetooth. This takes up to a minute and a half."); c2 = says("This takes up to a minute and a half"); check("what is being tried is said in full", c2 and not c2.property("truncated") and c2.property("lineCount") <= 3); shot("9-home-forced"); root.setProperty("asking", 4); view.grabWindow(); c = says("pair the phone with the car's Bluetooth")
check("with the service only the pairing is asked for", c and fits(c) and not says("Start head unit server")); root.setProperty("asking", 0)
root.setProperty("asking", 0); put(detail="Without a cable this phone does not find the car's hotspot: it wants the hotspot's address, which the car does not tell. With a cable it works."); c = says("which the car does not tell"); check("what the phone lacks is said in full", c and c.property("lineCount") <= 3 and not c.property("truncated"), c and c.property("lineCount")); shot("9-home-not-found")
put(detail="Without a cable the car needs the phone's internet: turn on Bluetooth tethering on the phone, and choose Bluetooth for the car's internet."); c = says("choose Bluetooth for the car's internet"); check("what the car lacks is said in full", c and not c.property("truncated") and c.property("lineCount") <= 3, c and c.property("lineCount")); shot("9-home-no-source")
put(byItself=1, hotspot="", leaf=1, side=0); view.grabWindow(); check("the settings fit with the hotspot's address too", rows_of("settings") <= 56 + 856 - 100 and find("Full screen") and find("Hotspot address"), rows_of("settings")); shot("9-settings-address")
_a = root.findChild(QObject, "addressKeys"); _p = root.findChild(QObject, "hotspotAddress").mapToScene(QPointF(150, 40)); commands.clear(); tap(int(_p.x()), int(_p.y())); check("a tap opens its keys", _a.isVisible() and _a.property("typed") == "")
for _c in "00100Z21A2B4": _c != "Z" and tap(*find(_c, _a))
_shown = root.findChild(QObject, "addressTyped"); check("the digits come in pairs", _shown.property("text") == "00:10:02:1A:2B:4\u2013", _shown.property("text")); tap(*find("Save", _a)); check("eleven are not enough", _a.isVisible() and not commands)
tap(*find("Delete", _a)); tap(*find("4", _a)); tap(*find("0", _a)); tap(*find("F", _a)); shot("9-address-keys"); tap(*find("Save", _a)); check("saved in two halves", not _a.isVisible() and commands == [(38, 0x001002), (33, 0x1A2B40)], commands)
put(hotspot="00:10:02:1A:2B:40"); shot("9-settings-address-there"); tap(int(_p.x()), int(_p.y())); check("what is there is shown again", _a.property("typed") == "0010021A2B40"); commands.clear(); tap(*find("Remove address", _a)); check("and can be taken away", commands == [(38, 0), (33, 0)] and not _a.isVisible(), commands)
put(hotspot=""); tap(int(_p.x()), int(_p.y()))
for _c in "01AAAAAAAAAA": tap(*find(_c, _a))
commands.clear(); tap(*find("Save", _a)); check("an address of many cannot be saved", _a.isVisible() and not commands); tap(*find("Cancel", _a)); put(leaf=0)
put(byItself=0, **SMALL)
put(identity=3); shot("9-home-no-certificate")
rescue = QQuickView(); rescue.setResizeMode(QQuickView.SizeRootObjectToView); rescue.resize(768, 1024)
rescue.setSource(QUrl.fromLocalFile(os.path.join(HERE, "qml", "Rescue.qml")))
r = rescue.rootObject()
check("the plain page loads, and has the signals", r is not None and all(hasattr(r, s) for s in ("command", "finger", "fullScreenAsked")))
for n, v in dict(FULL, head="Connect your phone", detail="Plug it in").items(): r.setProperty(n, v)
rescue.show(); loop = QEventLoop(); QTimer.singleShot(120, loop.quit); loop.exec(); rescue.grabWindow().save(os.path.join(OUT, "10-rescue.png"))
check("no complaints from Qt", not warnings, warnings)
sys.exit("FAILED: %s" % fails if fails else 0)
