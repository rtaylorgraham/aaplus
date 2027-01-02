"""The app's pages in a window on a PC, to look at and to tap: python tests/try_page.py [language]

Not the app: nothing connects. The keys play what the program would tell the page.
  C  a phone connects, step by step, and Android Auto comes      F  it fails at the step it is at
  D  the phone is gone                                           B  back from Android Auto to the page (as its arrow does)
  A  whose sound: none known / AA / the car                      T  a turn      S  a song
  W  a build with or without Wi-Fi                               M  small view / full screen
  1 to 7  so many steps done                                     Esc  close
A tap on the Sound switch, Try again and Back to Android Auto does what it would in the car."""
import os, sys
from PySide6.QtCore import QObject, QEvent, Qt, QTimer, QUrl
from PySide6.QtGui import QColor, QFont, QFontDatabase, QGuiApplication
from PySide6.QtQuick import QQuickView

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
app = QGuiApplication(sys.argv[:1])
if os.path.exists("C:/Windows/Fonts/segoeui.ttf"): QFontDatabase.addApplicationFont("C:/Windows/Fonts/segoeui.ttf")
app.setFont(QFont("Segoe UI"))
view = QQuickView(); view.setTitle("Android Auto+ pages - C connect, F fail, D disconnect, B back, A sound, T turn, S song, M small"); view.setResizeMode(QQuickView.SizeRootObjectToView)
view.setColor(QColor("#304050")); view.resize(768, 1024)
view.setSource(QUrl.fromLocalFile(os.path.join(HERE, "qml", "main.qml"))); root = view.rootObject()
if root is None: sys.exit("\n".join(e.toString() for e in view.errors()))
FULL = dict(safeX=10, safeY=56, safeWidth=748, safeHeight=856, freeY=56, layoutState=4, viewX=10, viewY=56, viewWidth=748, viewHeight=856)
SMALL = dict(safeX=8, safeY=320, safeWidth=748, safeHeight=576, freeY=499, layoutState=3, viewX=8, viewY=499, viewWidth=748, viewHeight=397, knobSize=76, knobY=511, fullX=668, gearX=580)
HEADS = ["Phone found", "Greeting the phone", "Securing the connection", "Waiting for the phone's consent", "Telling the phone about this screen", "Opening the channels"]


def put(**k):
    for n, v in k.items(): root.setProperty(n, v)


def waiting(): put(stage=0, connected=0, got=0, projecting=0, head="Connect your phone", detail="Plug the phone in and unlock it.", phone="", guiding=0, songTitle="")
def step(n):                                           # so many of the seven are done
    if n >= 7: put(stage=6, connected=1, got=6, head="Android Auto", detail="", phone="Pixel 8", projecting=1); return
    put(stage=min(5, max(1, n)), connected=1, got=n, projecting=0, head=HEADS[max(0, min(5, n - 1))], detail="This takes a few seconds.")


if len(sys.argv) > 1:
    f = os.path.join(HERE, "lang", sys.argv[1] + ".txt")
    put(wording="".join("%s\n%s\n" % tuple(x.strip() for x in l.split(" = ", 1)) for l in open(f, encoding="utf-8").read().splitlines() if " = " in l and not l.startswith(";")))
put(version="try", identity=1, wireless=0, carAudio=0, **FULL); waiting()
state = dict(n=0, small=False)
timer = QTimer(); timer.setInterval(900)


def tick():
    state["n"] += 1; step(state["n"])
    if state["n"] >= 7: timer.stop()


timer.timeout.connect(tick)
def connect(): state["n"] = 0; waiting(); timer.start()


def command(what, value):
    print("command(%d, %d)" % (what, value))
    if what == 36: put(carAudio=value)
    elif what == 1: connect()
    elif what in (2, 13) and root.property("stage") == 6: put(projecting=1 if what == 2 or value == 0 else 0)


root.command.connect(command)


class Keys(QObject):
    def eventFilter(self, o, e):
        if e.type() != QEvent.KeyPress: return False
        k = e.key()
        if k == Qt.Key_Escape: app.quit()
        elif k == Qt.Key_C: connect()
        elif k == Qt.Key_D: timer.stop(); state["n"] = 0; waiting()
        elif k == Qt.Key_F: timer.stop(); put(stage=8, projecting=0, head="It did not work", detail="The phone does not answer. Unplug it, wait a moment and plug it in again.")
        elif k == Qt.Key_B: put(projecting=0)
        elif k == Qt.Key_A: put(carAudio=(root.property("carAudio") + 1) % 3)
        elif k == Qt.Key_T: put(guiding=0 if root.property("guiding") else 1, sign=2, distance="350 m", turn="Turn left onto Station Road")
        elif k == Qt.Key_S: put(songTitle="" if root.property("songTitle") else "A song with a long name", songArtist="Somebody", playing=1)
        elif k == Qt.Key_W: put(wireless=0 if root.property("wireless") else 1)
        elif k == Qt.Key_M: state["small"] = not state["small"]; put(**(SMALL if state["small"] else FULL))
        elif Qt.Key_1 <= k <= Qt.Key_7: timer.stop(); state["n"] = k - Qt.Key_0; step(state["n"])
        else: return False
        return True


keys = Keys(); view.installEventFilter(keys); view.show(); print(__doc__); sys.exit(app.exec())
