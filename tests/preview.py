#!/usr/bin/env python3
"""The page (qml/) in a window on the PC, to try its buttons by hand. No phone and no car: a button's command is answered as the program
would (src/shell.cpp), so that the page shows the new value, and every command is printed.

    pip install PySide6
    python tests/preview.py            (Settings is the middle button of the bar at the bottom, with a page for each display; Advanced is at its top right)"""
import os
import sys
from PySide6.QtCore import QUrl
from PySide6.QtGui import QColor, QFont, QFontDatabase, QGuiApplication
from PySide6.QtQuick import QQuickView

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
app = QGuiApplication(sys.argv)
if os.path.exists("C:/Windows/Fonts/segoeui.ttf"): QFontDatabase.addApplicationFont("C:/Windows/Fonts/segoeui.ttf")
app.setFont(QFont("Segoe UI"))
view = QQuickView()
view.engine().warnings.connect(lambda ws: [print("page:", w.toString()) for w in ws])
view.setResizeMode(QQuickView.SizeRootObjectToView)
view.setColor(QColor("#304050"))
view.setTitle("Android Auto+ - the page, on the PC")
view.resize(768, 1024)                                  # the unit's screen
view.setSource(QUrl.fromLocalFile(os.path.join(HERE, "qml", "main.qml")))
root = view.rootObject()
if root is None: sys.exit("\n".join(e.toString() for e in view.errors()))
for n, v in dict(version="preview", head="Connect your phone", detail="This is the page alone, on the PC: nothing is connected.", lines="[preview] the page alone", identity=1,
                 safeX=10, safeY=56, safeWidth=748, safeHeight=856, freeY=56, layoutState=4, viewX=10, viewY=56, viewWidth=748, viewHeight=856).items(): root.setProperty(n, v)

SETS = {3: "resolution", 4: "fps", 6: "night0", 12: "map", 16: "transparency", 17: "picturesAhead", 18: "mapArea", 22: "voiceSource", 23: "voiceVolume", 24: "turnPictures", 25: "turnCard", 26: "mapSong", 27: "songAlone", 28: "carPosition", 29: "hudGuidance", 30: "mapZoom", 35: "keepRadio", 36: "carAudio", 37: "micClaim", 44: "radioButton"}      # the command, and the property the program sets after it


def command(what, v):
    print("command %d, %d" % (what, v), flush=True)
    if what in (19, 20): root.setProperty("mapWidth" if what == 19 else "mapHeight", v)
    elif what in SETS: root.setProperty(SETS[what], v)


root.command.connect(command)
view.show()
sys.exit(app.exec())
