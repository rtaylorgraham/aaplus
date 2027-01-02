// AAProdigy - the pages around the phone's picture, and the fingers on it, always dark, in Material Design 3 with the colours of SPAppstore. The program draws the
// picture itself, over everything here (src/screen.c), and sets the properties below from what it knows (src/shell.cpp).
import QtQuick 2.0

Item {
    id: plane
    width: 768; height: 1024

    // ---- set by the program ----
    property int safeX: 0
    property int safeY: 0
    property int safeWidth: 0
    property int safeHeight: 0
    property int freeY: 0                          // on the home screen a banner of the unit covers what is above
    property int viewX: 0                          // the phone's picture: the whole place, in the small view all that is free
    property int viewY: 0
    property int viewWidth: 0
    property int viewHeight: 0
    property int knobSize: 76                      // the two buttons on it in the small view; the program leaves holes in the picture for them
    property int knobY: 0
    property int gearX: 0
    property int fullX: 0
    property int carX: 0
    property int coverFull: 0                       // 1: a tap on the picture in the strip above opens full screen, and the car tells the program of it: no button for that
    property int barHeight: 0                      // not 0: they are at the right end of the phone's own bar, which is so high, over what it shows there, from barX on
    property int barX: 0
    property int barColour: 0                      // the phone's, 0xRRGGBB
    property int layoutState: 0                    // 3: a place on the home screen, 4: full screen
    property int mouseOnly: 0
    property int stage: 0                          // 1 to 6: how far the connection is, 7 ended, 8 failed
    property int got: 0                            // the last step reached, kept when it fails there
    property int connected: 0
    property int projecting: 0
    property int videoBad: 0                       // 1: the decoder does not work, 2: it is left alone until the user wants it, 3: an IHU 3.0's does not start
    property int planeRows: 0                      // an IHU 3.0: the unit itself draws the picture under this window, so many rows from the top of the place
    property int stockApp: 0
    property int identity: 0                       // 1: the certificate is good, 2: it cannot be used, 3: there is none, 0: not looked yet
    property bool lacking: identity > 1
    property int guiding: 0
    property int sign: 0
    property int playing: 0
    property string head: ""
    property string detail: ""
    property string turn: ""
    property string distance: ""
    property string songTitle: ""
    property string songArtist: ""
    property string cover: ""                      // the file of the song's picture
    property string phone: ""
    property string lines: ""
    property string version: ""
    property string wording: ""                      // the texts of these pages in the user's language: a line in English, a line as it is said (src/lang.c); none: English
    property var said: ({})
    onWordingChanged: { var a = wording.split("\n"), o = {}; for (var i = 0; i + 1 < a.length; i += 2) o[a[i]] = a[i + 1]; said = o; }
    function tr(s) { var t = said[s]; return t === undefined ? s : t; }      // Choice, Flip, Press, Slide and Step do it themselves
    property int resolution: 720
    property int fps: 30
    property int size: 100
    property int dpi: 0                            // a size of the user's own, 0: as "size" says
    property int dpiNormal: 134                    // what size 100 is in dpi
    property int dpiNew: 0
    property int asking: 0                         // a question over the settings, 1: how many dpi, 2: connect the phone anew?, 3: maps on a weak unit?, 4: how to connect
    function pickSize(v) {
        if (v === 0) { dpiNew = dpi > 0 ? dpi : Math.round(dpiNormal * size / 100); asking = 1; }
        else if (dpi > 0 || v !== size) { command(5, v); askAnew(); }
    }
    function pickDpi() { if (dpiNew !== dpi) { command(15, dpiNew); askAnew(); } else asking = 0; }
    // the driver display: the map, the song, both or none. The song alone is the map's stream too, painted dark (strip.c), so it goes from one to the other at once
    property bool mapThere: display > 0 && map > 0 && !(songAlone && mapSong)
    property bool songThere: display > 0 && map === 3 && mapSong > 0
    property bool songNext: false                  // what the warning on a weak unit is about: the song alone
    function pickMaps(on) {
        if (!on) command(12, 0);                   // off is the car's own again, whatever it shows there: until 3.8.33 a song below the map stayed, alone, as ours. Music alone is still its own switch
        else if (songThere) {
            command(27, 0);
            if (mapHeld) command(12, 3);           // tried again
        }
        else { songNext = false; if (oldUnit) asking = 3; else mapsOn(); }
    }
    function pickSong(on) {
        if (on && mapThere && map === 3) { if (songAlone) command(27, 0); command(26, 1); if (oldUnit && songRoom === 0 && !mapHeld) askAnew(); }      // at once, over the map's lower edge; from the next connection on the phone draws its map higher. Seen in a 3.0, the map looks cut off until then: so it is asked
        else if (on && mapThere) { command(26, 1); command(12, 3); askAnew(); }      // the old still map: the live one takes its place
        else if (on) { songNext = true; if (oldUnit) asking = 3; else mapsOn(); }
        else if (mapThere) command(26, 0);         // at once; the phone keeps the song's place free until the next connection
        else command(12, 0);                       // no more: the song taken away first would show the map for a moment
    }
    function mapsOn() {                            // the phone is told of the map at the start as well
        var s = songNext;
        if (s) { command(26, 1); command(27, 1); }
        else { if (mapSong) command(26, 0); if (songAlone) command(27, 0); }      // the switch showed it off
        command(12, 3); askAnew();
    }
    function askAnew() { asking = connected ? 2 : 0; }      // the phone is told these things once, at the start
    function connectAnew() { asking = 0; leaf = 0; command(1, 0); if (pages) command(13, 0); }
    function step(n) { dpiNew = Math.max(60, Math.min(400, dpiNew + n)); }
    property int night0: 0                         // the colours of Android Auto itself, not of these pages
    property int mic: 1
    property int wireless: 1
    property int carlife: 0                        // 1: CarLife+ (CarWith / Car+ / CarLife+) on Wi-Fi instead of Android Auto
    property string hotspot: ""                   // the address of the car's hotspot, as typed in
    property int byItself: 0                       // 1: the service that lets a phone come over Bluetooth runs
    property int air: 0                            // that service: 0 not in this package, 1 runs, 2 is being started, 3 does not start
    property int display: 2
    property int fullScreen: 1                     // by itself, when it is opened and when the car starts
    property int oldUnit: 0                        // 1: an IHU 3.0
    property int mapHeld: 0                        // the live map is left alone, as a run ended while it was starting
    property int smallDisplay: 0                   // 1: not the 12.3-inch driver display, which alone shows a map
    property int mapView: -1                       // what the car has the driver display show, 2 is taken for the map, -1: not known
    property int map: 0                            // a small map on the driver display, 1: when no route runs, 2: always, 3: a live one
    property int mapSong: 0                        // 1: the song is below that live map
    property int songAlone: 0                      // 1: and no map, the song alone
    property int songCover: 0                      // the song alone: 0 on plain ground, 1 on its own cover, blurred
    property int songRoom: 0                       // 1: the phone that is connected keeps its map above the song's place; -1: there is no room for one, and connecting anew makes none
    property int side: 0                           // the settings' two pages. 0: the center screen, 1: the driver display
    property int transparency: 20                  // of the card with the next turn on that live map, in percent
    property int mapWidth: 0                        // the live map's picture in a size of its own, for a driver display theme that shows more; 0: 640x480
    property int mapHeight: 0
    property int turnCard: 1                        // the next turn on the live map: 0 our card, 1 the one the phone draws itself, 2 none
    property int mapZoom: 100                       // of the live map, in percent: more is nearer
    property int mapTouch: 0                        // 1: a test, the zoom is two buttons that send a pinch to the phone at once
    property int hudGuidance: 0                     // 1: the next turn on the windscreen's head-up display, in a car that has one
    property int carPosition: 0                     // 1: the phone is offered the position from the car's own GPS; not on an IHU 3.0
    property int turnPictures: 1                    // 1: a roundabout is shown with the navigation app's own picture
    property int voiceVolume: 175                   // how loud directions and the assistant are beside the music, in percent of how the phone sends them
    property int keepRadio: 0                       // 1: a phone that starts to play by itself does not take the sound from the car's radio
    property int micClaim: 1                        // 1: the car is asked for its microphone, and for its noise canceler; 0: it is only opened
    property int warnY: -1                          // where the warning about calls is, above the phone's picture; -1: not shown
    property int callsQuiet: 0                      // 1: that warning is not shown
    property int carAudio: 0                        // whose sound plays: 0 not known, or not ours to change; 1 the phone's; 2 the car's, the radio say
    property int radioButton: 0                     // 1: a button for it on the small view as well
    property int voiceSource: 0                     // 1: directions and the assistant on the car's own source for them, with its own volume
    property int voiceLater: 0                      // 1: that was chosen while the app ran, and begins with its next start
    property int mapSmooth: 1                       // an IHU 3.0's live map: 1 the smoother one, 0 as before
    property int oldUnit30: 0                       // an IHU 3.0, which has none of that
    property int fixedPicture: 0                    // 1: the picture is on an IHU 3.0's video plane, 1280x720 or 1920x1080, always at 30
    property int mapArea: 0                         // how much of the live map the driver display's theme leaves free: 0 as the car's own, 1 larger, 2 all of it
    property int picturesAhead: 4                   // how many pictures the phone sends over a cable before an answer; fewer is quicker to the touch
    property int pages: 0                          // 1: these pages although the phone's picture could be shown, from the small view's gear

    signal fullScreenAsked()
    signal command(int what, int value)            // 1 try again, 2 back to Android Auto, 3 resolution (1280: upright, 720 x 1280), 4 fps, 5 size, 6 colours, 7 microphone, 8 wireless, 9 the decoder all the same, 10 a key, 11 the driver display, 12 its map, 13 the pages instead of the phone's picture, 14 full screen by itself, 15 the size in dpi, 16 how transparent the turn card on the live map is, 26 the song below that map, 32 an IHU 3.0's smoother map, 38 and 33 the hotspot's address in two halves, 42 Phone link: Android Auto or CarLife
    signal finger(int kind, int id, int x, int y)  // 0 down, 1 up, 2 moved, 3 that was all of a move; 1/10000 of the picture

    property bool full: layoutState === 4
    property bool small: layoutState === 3
    property bool showing: (full || (small && planeRows === 0)) && projecting === 1 && videoBad === 0 && pages === 0
    property int leaf: 0                           // 0 home, 1 settings, 2 log
    property bool advanced: false                   // the advanced settings, over everything, from a button on the settings
    function openSettings() { leaf = 1; command(13, 1); fullScreenAsked(); }
    function openPhone() { if (pages) command(13, 0); else command(2, 0); }
    function openFull() { if (stage === 6 && projecting === 0 && pages === 0) command(2, 0); fullScreenAsked(); }      // left in the phone's menu: back to it at once
    onStageChanged: { if (stage < 7) got = stage; }
    onConnectedChanged: { if (!connected) { got = 0; if (asking === 2) asking = 0; } else if (asking === 4) asking = 0; }
    onLeafChanged: { asking = 0; sizeKeys.visible = false; }
    onFullChanged: { asking = 0; sizeKeys.visible = false; if (!full) advanced = false }      // the advanced settings do not stay open over the small view
    onShowingChanged: { sizeKeys.visible = false; if (showing) { leaf = 0; side = 0; advanced = false; } }

    // ---- the colours, by the role they play: Material Design 3, dark, as SPAppstore ----
    property color back: "#131314"
    property color card: "#1e1e21"
    property color raised: "#2c2b30"               // what can be pressed, and is not the main thing
    property color line: "#47464b"
    property color ink: "#e3e3e3"
    property color soft: "#c4c7c5"
    property color primary: "#d8b9ff"              // the main thing to do
    property color overPrimary: "#3a1268"
    property color tonal: "#3a3642"
    property color overTonal: "#ece4f7"
    property color chosen: "#5b3390"               // the one that is used, and signs
    property color overChosen: "#f0e2ff"
    property color wrong: "#f2b8b5"
    property color good: "#6dd58c"                 // all is connected
    property color accent: "#c9a4ff"               // the logo's colour, light enough for small letters
    property color faint: "#9a9da0"                // what need not be read every time

    Rectangle {                                    // everything outside of the app's place stays see-through
        x: plane.safeX; y: plane.safeY; width: plane.safeWidth; height: plane.safeHeight
        color: plane.showing && plane.full ? (plane.planeRows > 0 ? "transparent" : "black") : plane.back
    }

    // ---- above the small view ----
    Banner { objectName: "banner"; visible: plane.small && height >= 110; x: plane.safeX; y: plane.safeY; width: plane.safeWidth; height: plane.freeY - plane.safeY }

    // ---- the phone's picture: only the fingers on it ----
    Item {
        id: glass
        visible: plane.showing
        x: plane.viewX; y: plane.viewY; width: plane.viewWidth; height: plane.planeRows > 0 ? plane.planeRows : plane.viewHeight
        Rectangle { anchors.fill: parent; color: "black"; visible: plane.planeRows === 0 }
        function tell(kind, id, x, y) {
            plane.finger(kind, id, Math.round(x * 10000 / Math.max(1, width)), Math.round(y * 10000 / Math.max(1, height)));
        }
        MultiPointTouchArea {
            anchors.fill: parent
            enabled: plane.showing && plane.mouseOnly === 0
            minimumTouchPoints: 1; maximumTouchPoints: 5
            onPressed: { for (var i = 0; i < touchPoints.length; i++) glass.tell(0, touchPoints[i].pointId, touchPoints[i].x, touchPoints[i].y); }
            onUpdated: {
                for (var i = 0; i < touchPoints.length; i++) glass.tell(2, touchPoints[i].pointId, touchPoints[i].x, touchPoints[i].y);
                glass.tell(3, 0, 0, 0);
            }
            onReleased: { for (var i = 0; i < touchPoints.length; i++) glass.tell(1, touchPoints[i].pointId, touchPoints[i].x, touchPoints[i].y); }
            onCanceled: { for (var i = 0; i < touchPoints.length; i++) glass.tell(1, touchPoints[i].pointId, touchPoints[i].x, touchPoints[i].y); }
        }
        MouseArea {
            anchors.fill: parent
            enabled: plane.showing && plane.mouseOnly === 1
            visible: enabled
            onPressed: glass.tell(0, 0, mouse.x, mouse.y)
            onPositionChanged: { glass.tell(2, 0, mouse.x, mouse.y); glass.tell(3, 0, 0, 0); }
            onReleased: glass.tell(1, 0, mouse.x, mouse.y)
            onCanceled: glass.tell(1, 0, 0, 0)
        }
    }

    // ---- the small view with the phone's picture in it: one to three buttons, in the phone's bar ----
    Rectangle {
        objectName: "bar"; visible: plane.showing && plane.small && plane.barHeight > 0; color: "#" + ("00000" + plane.barColour.toString(16)).slice(-6)
        x: plane.barX; y: plane.knobY; width: plane.viewX + plane.viewWidth - x; height: plane.barHeight
        MouseArea { anchors.fill: parent }          // nothing between them goes to the phone
        BarKey { objectName: "barCar"; visible: plane.carAudio > 0 && plane.radioButton === 1; sign: plane.carAudio === 1 ? "smartphone" : "radio"; x: plane.carX - plane.barX; onHit: plane.command(36, plane.carAudio === 1 ? 2 : 1) }
        BarKey { objectName: "barGear"; sign: "settings"; x: plane.gearX - plane.barX; onHit: plane.openSettings() }
        BarKey { objectName: "barFull"; visible: plane.coverFull === 0; sign: "full"; x: plane.fullX - plane.barX; onHit: plane.openFull() }
    }
    // ---- and where there is no room for that, on the picture, at the top right ----
    Item {
        visible: plane.showing && plane.small && plane.barHeight === 0
        Knob { objectName: "smallCar"; visible: plane.carAudio > 0 && plane.radioButton === 1; strong: true; width: plane.knobSize; height: width; sign: plane.carAudio === 1 ? "smartphone" : "radio"; x: plane.carX; y: plane.knobY; onHit: plane.command(36, plane.carAudio === 1 ? 2 : 1) }      // it shows whose sound plays now (up to 3.8.25: whose a tap brings, which read the wrong way round); a tap brings
        Knob { objectName: "smallGear"; strong: true; width: plane.knobSize; height: width; sign: "settings"; x: plane.gearX; y: plane.knobY; onHit: plane.openSettings() }
        Knob { objectName: "smallFull"; visible: plane.coverFull === 0; strong: true; width: plane.knobSize; height: width; sign: "full"; x: plane.fullX; y: plane.knobY; onHit: plane.openFull() }
    }

    // ---- the warning about calls, above the phone's picture in both views ----
    Rectangle {
        objectName: "callsWarning"; visible: plane.showing && plane.warnY >= 0; x: plane.viewX; y: plane.warnY; width: plane.viewWidth; height: 104; color: plane.card
        Text { objectName: "callsWarningText"; x: 16; width: parent.width - 16 - 362; anchors.verticalCenter: parent.verticalCenter; wrapMode: Text.WordWrap; maximumLineCount: 3; elide: Text.ElideRight; text: plane.tr("The phone is not connected to the car's Bluetooth: calls will not go through the car."); textFormat: Text.PlainText; color: plane.ink; font.pixelSize: 22 }
        Press { objectName: "warnNever"; label: "Don't show again"; width: 240; height: 64; anchors { right: warnOk.left; rightMargin: 10; verticalCenter: parent.verticalCenter } onHit: plane.command(39, 2) }
        Press { id: warnOk; objectName: "warnOk"; strong: true; label: "OK"; width: 88; height: 64; anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter } onHit: plane.command(39, 1) }
    }

    // ---- the small view without it ----
    Item {
        id: tile
        visible: plane.small && !plane.showing
        x: plane.safeX + 28; y: plane.freeY + 16; width: plane.safeWidth - 56; height: plane.safeY + plane.safeHeight - plane.freeY - 32
        property bool live: plane.stage === 6
        property bool song: live && plane.songTitle !== ""
        MouseArea { anchors.fill: parent; onClicked: plane.openFull() }
        Turn { visible: tile.live && plane.guiding === 1; width: parent.width - 108; height: tile.song ? parent.height - 130 : parent.height; large: 60 }
        Item {                                     // the logo in its ring, what is going on, and whose sound plays
            id: brief
            visible: !(tile.live && plane.guiding === 1)
            width: parent.width; height: tile.song ? parent.height - 124 : parent.height
            property bool ringed: !plane.lacking && height >= 150
            Ring {
                objectName: "tileRing"; visible: brief.ringed
                k: Math.min(0.5, (parent.height - 8) / 420); y: (parent.height - height) / 2
                reached: tile.live ? 7 : plane.connected ? Math.max(plane.got, 1) : 0; going: plane.connected > 0 && plane.stage < 6; failed: plane.stage === 8
            }
            Column {
                x: brief.ringed ? 420 * Math.min(0.5, (parent.height - 8) / 420) + 24 : 0
                width: parent.width - x - (tileSound.visible ? 0 : 104); spacing: 6
                y: (parent.height - height) / 2
                Text { width: parent.width - (tileSound.visible ? 104 : 0); elide: Text.ElideRight; wrapMode: Text.WordWrap; maximumLineCount: 2; font.pixelSize: 34; textFormat: Text.PlainText
                       color: plane.stage === 8 ? plane.wrong : tile.live ? plane.good : plane.ink
                       text: tile.live ? (plane.carlife ? "CarLife" : "Android Auto") : plane.lacking ? plane.tr("One thing is missing") : plane.head }
                Text { width: parent.width - (tileSound.visible ? 104 : 0); visible: text !== ""; wrapMode: Text.WordWrap; maximumLineCount: tileSound.visible ? 2 : 5; elide: Text.ElideRight; font.pixelSize: text.length > 90 ? 22 : 24; color: plane.soft; textFormat: Text.PlainText
                       text: tile.live ? plane.tr("Tap to open it") : plane.lacking ? plane.tr("Tap to see what") : plane.detail }
                Item { width: 1; height: 8; visible: tileSound.visible }
                Rectangle {                        // as on the full page, without its name: there is no room for it
                    id: tileSound
                    objectName: "tileAudio"
                    visible: plane.carAudio > 0 && !plane.lacking && !plane.videoBad
                    width: Math.min(parent.width, 444); height: 60; radius: 30; color: plane.card
                    property real part: (width - 8) / 2
                    Rectangle { x: plane.carAudio === 1 ? 4 + tileSound.part : 4; y: 4; width: tileSound.part; height: 52; radius: 26; color: plane.chosen; Behavior on x { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } } }
                    Repeater {
                        model: plane.carlife ? ["Car audio", "CarLife"] : ["Car audio", "AA"]
                        Item {
                            x: 4 + index * tileSound.part; y: 4; width: tileSound.part; height: 52
                            property bool mine: (plane.carAudio === 1) === (index === 1)
                            Rectangle { anchors.fill: parent; radius: 26; color: plane.overTonal; opacity: half.pressed ? 0.12 : 0 }
                            Text { anchors.centerIn: parent; text: plane.tr(modelData); color: parent.mine ? plane.overChosen : plane.soft; font.pixelSize: 22 }
                            MouseArea { id: half; anchors.fill: parent; anchors.topMargin: -8; anchors.bottomMargin: -8; onClicked: { if (!parent.mine) plane.command(36, index === 1 ? 1 : 2); } }
                        }
                    }
                }
            }
        }
        Song { visible: tile.song; anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
               height: 110 }
        Knob { objectName: "gear"; strong: true; width: 92; height: 92; sign: "settings"; anchors { right: parent.right; top: parent.top } onHit: plane.openSettings() }
    }

    // ---- in full screen, as long as there is no picture ----
    Item {
        id: page
        property int touched: -1                   // of the bar below
        visible: plane.full && !plane.showing
        x: plane.safeX + 24; y: plane.safeY + 20; width: plane.safeWidth - 48; height: plane.safeHeight - 20 - 116

        // -- home: the logo in its ring, how far the connection is, whose sound, and what to do --
        Item {
            id: status
            anchors.fill: parent
            visible: plane.leaf === 0
            property bool live: plane.stage === 6
            property bool bad: plane.stage === 8 || plane.videoBad > 0
            property bool turn: live && plane.guiding === 1 && plane.videoBad === 0
            property bool song: live && plane.songTitle !== "" && plane.videoBad === 0
            property int steps: live ? 7 : plane.connected ? Math.max(plane.got, 1) : 0
            property bool under: plane.connected > 0 && plane.stage < 6
            property bool back: live && !plane.carlife && (plane.projecting === 0 || plane.pages === 1) && plane.videoBad === 0      // there is a picture to go back to
            Item {
                visible: !plane.lacking
                anchors.fill: parent
                property real room: height - (way.visible ? way.height + 12 : 0) - (tune.visible ? tune.height + 12 : 0)
                Column {                           // all of it in the middle of the room there is
                    id: group
                    width: parent.width; spacing: 0
                    y: Math.max(0, (parent.room - height) / 2 - (status.turn || status.song ? 0 : 12))
                    Behavior on y { NumberAnimation { duration: 300; easing.type: Easing.OutCubic } }
                    Ring {
                        id: ring
                        objectName: "ring"
                        k: status.turn && status.song ? 0.36 : status.turn || status.song ? 0.5 : status.live ? 0.7 : !plane.connected ? 0.78 : 0.82
                        anchors.horizontalCenter: parent.horizontalCenter
                        reached: status.steps; going: status.under; failed: plane.stage === 8
                        Behavior on k { NumberAnimation { duration: 300; easing.type: Easing.OutCubic } }
                        scale: ringArea.pressed ? 0.96 : 1
                        Behavior on scale { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
                        MouseArea { id: ringArea; objectName: "ringBack"; anchors.fill: parent; enabled: status.back; onClicked: plane.openPhone() }
                    }
                    Item { width: 1; height: status.live ? 10 : 20 }
                    Text {
                        objectName: "homeStep"; visible: status.under
                        width: parent.width; height: 34; horizontalAlignment: Text.AlignHCenter; color: plane.accent; font.pixelSize: 22
                        property variant model: ["Hello", "Secure", "Consent", "Setup", "Open", "Run"]      // the step that is under way; the first, the link, is done as soon as there is a phone
                        text: plane.tr(model[Math.max(0, Math.min(5, status.steps - 1))])
                    }
                    Text {
                        id: headline
                        objectName: "homeHead"
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: 640; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap; maximumLineCount: 2; elide: Text.ElideRight; textFormat: Text.PlainText
                        text: plane.videoBad ? plane.tr("Connected, but there is no picture") : status.live ? (plane.carlife ? plane.tr("CarLife is connected") : plane.tr("Android Auto is connected")) : plane.head
                        color: status.bad ? plane.wrong : status.live ? plane.good : plane.ink; font.pixelSize: 38
                        onTextChanged: turned.restart()      // what is new is seen to be new
                        NumberAnimation { id: turned; target: headline; property: "opacity"; from: 0.25; to: 1; duration: 260; easing.type: Easing.OutCubic }
                    }
                    Item { width: 1; height: 8 }
                    Text {
                        objectName: "homeDetail"
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: 580; horizontalAlignment: Text.AlignHCenter; visible: text !== ""; wrapMode: Text.WordWrap; maximumLineCount: 3; elide: Text.ElideRight; textFormat: Text.PlainText
                        color: plane.soft; font.pixelSize: 24; lineHeight: 1.15
                        text: plane.videoBad === 2 ? plane.tr("The last run ended while the car's video decoder was starting, so it is left alone. Try it only when parked.")
                            : plane.videoBad === 3 ? plane.tr("The car's video decoder does not start. Unplug the phone, wait ten seconds and plug it in again.")
                            : plane.videoBad ? plane.tr("The car's video decoder could not be used. The log says at which step.") : status.live ? plane.phone : plane.detail
                    }
                    Item {                         // how to connect: for who asks, not for everybody every time
                        objectName: "homeHow"
                        visible: !plane.connected && !plane.videoBad
                        anchors.horizontalCenter: parent.horizontalCenter; width: how.width + 48; height: 60
                        Text { id: how; anchors.centerIn: parent; text: plane.tr("How to connect"); textFormat: Text.PlainText; color: plane.accent; font.pixelSize: 24; opacity: howArea.pressed ? 0.6 : 1 }
                        MouseArea { id: howArea; anchors.fill: parent; onClicked: plane.asking = 4 }
                    }
                    Item { width: 1; height: 22; visible: sound.visible }
                    Row {                          // whose sound: the car's own, or Android Auto's
                        id: sound
                        objectName: "carAudio"
                        visible: plane.carAudio > 0 && !plane.videoBad
                        anchors.horizontalCenter: parent.horizontalCenter; spacing: 18
                        Text { height: 64; verticalAlignment: Text.AlignVCenter; text: plane.tr("Sound"); color: plane.soft; font.pixelSize: 24 }
                        Rectangle {
                            width: 484; height: 64; radius: 32; color: plane.card
                            Rectangle { x: plane.carAudio === 1 ? 244 : 4; y: 4; width: 236; height: 56; radius: 28; color: plane.chosen; Behavior on x { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } } }
                            Repeater {
                                model: plane.carlife ? ["Car audio", "CarLife"] : ["Car audio", "AA"]
                                Item {
                                    x: 4 + index * 240; y: 4; width: 236; height: 56
                                    property bool mine: (plane.carAudio === 1) === (index === 1)
                                    Rectangle { anchors.fill: parent; radius: 28; color: plane.overTonal; opacity: side.pressed ? 0.12 : 0 }
                                    Text { anchors.centerIn: parent; text: plane.tr(modelData); color: parent.mine ? plane.overChosen : plane.soft; font.pixelSize: 24 }
                                    MouseArea { id: side; anchors.fill: parent; anchors.topMargin: -12; anchors.bottomMargin: -12; onClicked: { if (!parent.mine) plane.command(36, index === 1 ? 1 : 2); } }
                                }
                            }
                        }
                    }
                    Item { width: 1; height: 22 }
                    Row {
                        objectName: "homeButtons"
                        anchors.horizontalCenter: parent.horizontalCenter
                        spacing: 16
                        Press { visible: plane.videoBad === 2; width: 280; strong: true; label: "Try anyway"; onHit: plane.command(9, 0) }
                        Rectangle {                    // back to the phone's picture: quiet, in the colour of the ring it belongs to. The ring itself does the same
                            id: back
                            objectName: "homeBack"
                            visible: status.back
                            width: 380; height: 76; radius: 38; color: "transparent"; border.width: 2; border.color: "#806dd58c"
                            Rectangle { anchors.fill: parent; radius: parent.radius; color: plane.good; opacity: backArea.pressed ? 0.22 : 0.08; Behavior on opacity { NumberAnimation { duration: 140 } } }
                            Row {
                                anchors.centerIn: parent; spacing: 10
                                Text { text: plane.tr("Back to Android Auto"); textFormat: Text.PlainText; color: plane.good; font.pixelSize: 26 }
                                Image { y: 4; width: 28; height: 28; smooth: true; source: "icons/go.png" }
                            }
                            MouseArea { id: backArea; anchors.fill: parent; onClicked: plane.openPhone() }
                        }
                        Press { width: 240; strong: plane.stage > 6; label: "Try again"; onHit: plane.command(1, 0) }
                        Press { visible: plane.wireless && (plane.byItself || plane.air) && !plane.connected; width: 240; label: "Force Wi-Fi"; onHit: plane.command(34, 0) }     // for tests: without a cable, at once
                    }
                }
                Card {
                    id: way
                    visible: status.turn
                    anchors { bottom: tune.visible ? tune.top : parent.bottom; bottomMargin: tune.visible ? 12 : 0 }
                    width: parent.width; height: 140
                    Turn { x: 24; width: parent.width - 48; height: parent.height }
                }
                Card {
                    id: tune
                    visible: status.song
                    anchors { bottom: parent.bottom }
                    width: parent.width; height: 116
                    Song { x: 24; width: parent.width - 40; height: parent.height }
                }
            }
            Card {                                 // the one thing the user has to bring
                visible: plane.lacking
                anchors.fill: parent
                Image { x: 28; y: 28; width: 112; height: 112; smooth: true; source: "icons/logo.png" }
                Text { x: 164; y: 28; width: parent.width - 192; height: 112; verticalAlignment: Text.AlignVCenter; wrapMode: Text.WordWrap; maximumLineCount: 2; color: plane.wrong; font.pixelSize: 36
                       text: plane.identity === 3 ? plane.tr("No certificate could be loaded") : plane.tr("Your certificate cannot be used") }
                Column {                           // the one thing the user has to bring
                    visible: true
                    x: 28; y: 176; width: parent.width - 56; spacing: 18
                    Text { width: parent.width; wrapMode: Text.WordWrap; color: plane.ink; font.pixelSize: 26
                           text: plane.identity === 2 ? plane.tr("The two certificate files you put on the USB stick do not belong together, or are damaged. The log says more.")
                                                      : plane.tr("The built-in certificate could not be loaded. The app file may be damaged; reinstalling it should help. The log says more.") }
                    Text { width: parent.width; wrapMode: Text.WordWrap; color: plane.soft; font.pixelSize: 26; lineHeight: 1.25; textFormat: Text.PlainText
                           text: plane.identity === 2 ? plane.tr("Take those two files off the stick to fall back to the built-in certificate, or replace them with a matching headunit.crt and headunit.key.")
                                                      : plane.tr("Android Auto+ ships with a certificate, so normally you need bring nothing. To use your own instead, put a matching headunit.crt and headunit.key in a folder named AAProdigy on a USB stick.") }
                }
            }
        }

        // -- settings --
        Column {
            objectName: "settings"; visible: plane.leaf === 1
            property bool mapped: plane.mapThere && plane.map === 3 && !plane.smallDisplay      // the live map, and what belongs to it
            property int more: plane.mic ? 0 : 1
            property int lineHeight: 88
            property int cardHeight: [112, 100][more]
            id: rows
            width: parent.width; spacing: 12
            Item {
                width: parent.width; height: 60
                Text { anchors.verticalCenter: parent.verticalCenter; width: parent.width - 172 - (!plane.carlife && plane.stage === 6 && plane.videoBad === 0 ? 342 : 0); fontSizeMode: Text.HorizontalFit; minimumPixelSize: 26; text: plane.tr("Settings"); color: plane.ink; font.pixelSize: 38 }
                Press { visible: !plane.carlife && plane.stage === 6 && plane.videoBad === 0; anchors.right: parent.right; width: 330; height: 60; strong: true; label: "Open Android Auto"; onHit: plane.openPhone() }
                Press { objectName: "advancedOpen"; anchors.right: parent.right; anchors.rightMargin: !plane.carlife && plane.stage === 6 && plane.videoBad === 0 ? 342 : 0; width: 160; height: 60; label: "Advanced"; onHit: plane.advanced = true }
            }
            Rectangle {                            // which display the settings below are for
                width: parent.width; height: 68; radius: 34; color: plane.card
                Repeater {
                    model: ["Center screen", "Driver display"]
                    Rectangle {
                        x: 4 + index * (parent.width - 8) / 2; y: 4; width: (parent.width - 8) / 2; height: 60; radius: 30; color: plane.side === index ? plane.chosen : "transparent"
                        Text { anchors.centerIn: parent; text: plane.tr(modelData); color: plane.side === index ? plane.overChosen : plane.soft; font.pixelSize: 27 }
                        MouseArea { anchors.fill: parent; onClicked: plane.side = index }
                    }
                }
            }
            Column {
                objectName: "centerRows"; visible: plane.side === 0
                width: parent.width; spacing: 12
                Card {                                 // how Android Auto looks
                    width: parent.width; height: looks.height + 8
                    Column {
                        id: looks
                        y: 4; width: parent.width
                        Choice { width: parent.width; height: rows.lineHeight; name: "Theme"; values: [0, 1, 2]; texts: ["Auto", "Light", "Dark"]; now: plane.night0; onPicked: plane.command(6, value) }
                        Choice { width: parent.width; height: rows.lineHeight; name: "Size"; values: [80, 100, 125, 0]; texts: ["Small", "Normal", "Large", plane.dpi > 0 ? plane.dpi + " dpi" : "DPI"]; now: plane.dpi > 0 ? 0 : plane.size; onPicked: plane.pickSize(value) }
                        Choice { width: parent.width; height: rows.lineHeight; name: "Resolution"; values: plane.fixedPicture !== 0 ? [720, 1080] : plane.oldUnit ? [480, 720, 1080] : [480, 720, 1080, 1280]; texts: plane.fixedPicture !== 0 ? ["720p", "1080p"] : ["480p", "720p", "1080p", "Portrait"]; now: plane.resolution; onPicked: { if (value !== now) { plane.command(3, value); plane.askAnew(); } } }
                        Choice { visible: plane.fixedPicture === 0; width: parent.width; height: rows.lineHeight; name: "FPS"; values: [30, 60]; texts: ["30", "60"]; now: plane.fps; onPicked: { if (value !== now) { plane.command(4, value); plane.askAnew(); } } }
                    }
                }
                Row {
                    width: parent.width; spacing: parent.spacing
                    Flip { objectName: "wifi"; visible: !plane.wireless; width: (parent.width - parent.spacing) / 2; height: rows.cardHeight; name: "Wi-Fi"; hint: "Cable only"; now: plane.wireless; onPicked: plane.command(8, value) }      // as the microphone below
                    Flip { objectName: "fullScreen"; width: plane.wireless && !hotspotCard.visible ? parent.width : (parent.width - parent.spacing) / 2; height: rows.cardHeight; name: "Full screen"; hint: "At start"; now: plane.fullScreen; onPicked: plane.command(14, value) }
                    Card {
                        id: hotspotCard
                        objectName: "hotspotAddress"; visible: plane.wireless === 1 && (plane.byItself === 1 || plane.air > 0 || plane.hotspot !== "")
                        width: (parent.width - parent.spacing) / 2; height: rows.cardHeight
                        Text { x: 24; anchors { bottom: parent.verticalCenter; bottomMargin: 0 } text: "Hotspot address"; color: plane.ink; font.pixelSize: 27 }
                        Text { x: 24; anchors { top: parent.verticalCenter; topMargin: 3 } text: plane.hotspot !== "" ? plane.hotspot : "Tap to enter"; color: plane.soft; font.pixelSize: 21 }
                        MouseArea { anchors.fill: parent; onClicked: addressKeys.open(plane.hotspot) }
                    }
                }
                Flip { objectName: "microphone"; visible: !plane.mic; width: parent.width; height: rows.cardHeight; name: "Microphone"; now: plane.mic; onPicked: plane.command(7, value) }      // only for who had it off: else there is no way back
            }
            Column {
                objectName: "driverRows"; visible: plane.side === 1
                width: parent.width; spacing: 12
                Flip { objectName: "maps"; width: parent.width; height: 96; name: "Map"; now: plane.mapThere ? 1 : 0; onPicked: plane.pickMaps(value)
                       hint: plane.smallDisplay ? "Only the turns: a map needs the 12.3-inch display" : now && plane.mapHeld ? "Stopped after a restart. Turn off and on to retry."
                       : now && plane.mapView >= 0 && plane.mapView !== 2 ? "No map there? Set its application to Map in the car" : "Set the driver display application to Map" }
                Flip { objectName: "song"; visible: !plane.smallDisplay; width: parent.width; height: 96; name: "Music"; hint: rows.mapped ? "The song, below the map" : now && plane.mapHeld ? "Stopped after a restart. Turn off and on to retry." : "The song with its cover"; now: plane.songThere ? 1 : 0; onPicked: plane.pickSong(value) }
                Choice { objectName: "songCover"; visible: !plane.smallDisplay && plane.oldUnit === 1 && plane.songThere && !plane.mapThere; width: parent.width; height: 88; name: "Background"; values: [0, 1]; texts: ["Plain", "Cover"]; now: plane.songCover; onPicked: { if (value !== now) plane.command(41, value); } }
                Slide { objectName: "mapZoom"; visible: rows.mapped && plane.mapTouch === 0; width: parent.width; height: 80; name: "Map zoom"; hint: "Lower: more road"; now: plane.mapZoom; lo: 60; hi: 170; by: 5; onPicked: { plane.command(30, value); plane.askAnew(); } }
                Card {
                    objectName: "mapPinch"; visible: rows.mapped && plane.mapTouch === 1; width: parent.width; height: 80
                    Text { x: 24; height: parent.height; verticalAlignment: Text.AlignVCenter; text: plane.tr("Map zoom (test)"); color: plane.ink; font.pixelSize: 27 }
                    Row {
                        anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter } spacing: 12
                        Press { width: 130; height: 60; label: "\u2212"; onHit: plane.command(31, 0) }
                        Press { width: 130; height: 60; label: "+"; onHit: plane.command(31, 1) }
                    }
                }
                Slide { objectName: "transparency"; visible: rows.mapped && plane.turnCard === 0; width: parent.width; height: 80; name: "Transparency"; hint: "Turn card on the map"; now: plane.transparency; onPicked: plane.command(16, value) }
                Card {
                    objectName: "turnCard"; visible: rows.mapped; width: parent.width; height: 80
                    Choice { width: parent.width; height: 80; name: "Turn by turn"; values: [2, 1, 0]; texts: ["Off", "App", "Ours"]; now: plane.turnCard; onPicked: plane.command(25, value) }
                }
                Flip { objectName: "hudGuidance"; width: parent.width; height: 84; name: "Head-up display"; hint: "The next turn, in a car that has one"; now: plane.hudGuidance; onPicked: plane.command(29, value) }
            }
        }

        // -- the last lines of the log --
        Item {
            visible: plane.leaf === 2
            anchors.fill: parent
            Text { id: logs; text: plane.tr("Log"); color: plane.ink; font.pixelSize: 38 }
            Text { anchors { right: parent.right; baseline: logs.baseline }
                   text: "Android Auto+ " + plane.version; color: plane.soft; font.pixelSize: 22 }
            Card {
                anchors { top: logs.bottom; topMargin: 12; bottom: parent.bottom }
                width: parent.width; clip: true
                Text { anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 16 }
                       text: plane.lines; textFormat: Text.PlainText; color: plane.soft; font.pixelSize: 18; wrapMode: Text.WrapAnywhere }
            }
        }
    }

    // ---- the bar at the bottom ----
    Rectangle {
        visible: page.visible
        x: plane.safeX; y: plane.safeY + plane.safeHeight - 100; width: plane.safeWidth; height: 100
        color: plane.card
        Row {
            anchors.fill: parent
            Repeater {
                model: ["home", "settings", "log"]
                Item {
                    width: plane.safeWidth / 3; height: 100
                    Rectangle { x: (parent.width - width) / 2; y: 9; width: 116; height: 52; radius: 26; color: plane.leaf === index ? plane.chosen : page.touched === index ? plane.raised : "transparent" }
                    Image { x: (parent.width - width) / 2; y: 15; width: 40; height: 40; smooth: true; source: "icons/" + modelData + ".png" }
                    Text { y: 65; width: parent.width; horizontalAlignment: Text.AlignHCenter; text: [plane.tr("Home"), plane.tr("Settings"), plane.tr("Log")][index]; font.pixelSize: 20; font.bold: plane.leaf === index; color: plane.leaf === index ? plane.ink : plane.soft }
                    MouseArea { anchors.fill: parent; onPressed: page.touched = index; onReleased: page.touched = -1; onCanceled: page.touched = -1; onClicked: { plane.leaf = index; if (index === 0 && plane.stage !== 6 && plane.pages) plane.command(13, 0); } }
                }
            }
        }
    }

    // ---- a question over all of it ----
    Item {
        visible: page.visible && plane.asking > 0
        x: plane.safeX; y: plane.safeY; width: plane.safeWidth; height: plane.safeHeight
        Rectangle { anchors.fill: parent; color: "black"; opacity: 0.6 }
        MouseArea { objectName: "beside"; anchors.fill: parent; onClicked: plane.asking = 0 }
        Rectangle {
            anchors.centerIn: parent
            width: 660; height: words.height + 56; radius: 28; color: plane.raised
            MouseArea { anchors.fill: parent }     // ask: a finger between the buttons does not close it
            Column {
                id: words
                x: 28; y: 28; width: parent.width - 56; spacing: 24
                Text { width: parent.width; color: plane.ink; font.pixelSize: 34; text: plane.asking === 4 ? plane.tr("How to connect") : plane.asking === 1 ? plane.tr("Size in dpi") : plane.asking === 3 ? plane.tr("This head unit lacks power") : plane.tr("Reconnect the phone?") }
                Choice { objectName: "phoneLink"; visible: plane.asking === 4; width: 496; height: 64; values: [0, 1]; texts: ["Android Auto", "CarLife"]; now: plane.carlife; onPicked: plane.command(42, value) }      // which phone link: here, as neither page of settings has room for another line
                Text { objectName: "homeWays"; visible: plane.asking === 4; width: parent.width; wrapMode: Text.WordWrap; color: plane.soft; font.pixelSize: 24; lineHeight: 1.15; textFormat: Text.PlainText
                       text: plane.carlife ? plane.tr("CarLife over Wi-Fi: join the car and the phone to the same Wi-Fi network (the phone's hotspot is easiest), then open CarLife, Car+ or CarWith on the phone and start the connection to this car.")
                           : (plane.wireless && plane.byItself ? "By cable: plug the phone in and unlock it." : plane.tr("By cable: plug the phone in and unlock it. It does not matter if it is plugged in already. While this app is open, the car's own Android Auto leaves the phone alone."))
                           + (!plane.wireless ? "" : plane.byItself ? "\n\nWithout a cable: pair the phone with the car's Bluetooth, leave its Wi-Fi on and turn on its Bluetooth tethering. The car's internet connection must be Bluetooth." : plane.air === 3 ? "\n\nWithout a cable: that part of the app does not start. In Homebrew, remove Android Auto+, restart the car's screen and install it again." : plane.air ? "\n\nWithout a cable: that part of the app does not run yet. It is being started, which can take half a minute." : "\n\n" + plane.tr("By Wi-Fi: join the car to the phone's hotspot. In Android Auto's settings on the phone, tap Version ten times for the developer mode, then menu: Start head unit server.")) }
                Text { visible: plane.asking !== 4; width: parent.width; wrapMode: Text.WordWrap; color: plane.soft; font.pixelSize: 25
                       text: plane.asking === 1 ? plane.tr("Higher is larger. Normal is %d.").replace("%d", plane.dpiNormal)
                           : plane.asking === 3 ? plane.tr("Don't expect good performance with maps on the driver display.")
                           : plane.tr("The change shows after that. Music stops for a few seconds.") }
                Row {
                    visible: plane.asking === 1; spacing: 12
                    Press { width: 104; label: "-10"; onHit: plane.step(-10) }
                    Press { width: 104; label: "-1"; onHit: plane.step(-1) }
                    Text { width: 140; height: 76; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; text: plane.dpiNew; color: plane.ink; font.pixelSize: 46 }
                    Press { width: 104; label: "+1"; onHit: plane.step(1) }
                    Press { width: 104; label: "+10"; onHit: plane.step(10) }
                }
                Press { visible: plane.asking === 4; width: 604; strong: true; label: "Close"; onHit: plane.asking = 0 }
                Row {
                    visible: plane.asking !== 4; spacing: 16
                    Press { width: 294; label: plane.asking === 2 ? "Later" : "Cancel"; onHit: plane.asking = 0 }
                    Press { width: 294; strong: true; label: plane.asking === 1 ? "Use this size" : plane.asking === 3 ? "Turn on anyway" : "Reconnect"
                            onHit: { if (plane.asking === 1) plane.pickDpi(); else if (plane.asking === 3) plane.mapsOn(); else plane.connectAnew(); } }
                }
            }
        }
    }

    // ---- the advanced settings, over all of it (reached from a button on the settings) ----
    Item {
        objectName: "advancedPage"
        visible: page.visible && plane.advanced
        x: plane.safeX; y: plane.safeY; width: plane.safeWidth; height: plane.safeHeight
        Rectangle { anchors.fill: parent; color: plane.back }
        MouseArea { anchors.fill: parent }     // nothing leaks through to the page behind
        Column {
            objectName: "advancedRows"
            x: 24; y: 12; width: parent.width - 48; spacing: 6
            Item {
                width: parent.width; height: 60
                Press { width: 120; height: 60; label: "Back"; onHit: plane.advanced = false }
                Text { anchors { left: parent.left; leftMargin: 140; verticalCenter: parent.verticalCenter } text: plane.tr("Advanced"); color: plane.ink; font.pixelSize: 38 }
            }
            Step { objectName: "picturesAhead"; width: parent.width; height: 82; name: "Frames ahead (cable)"; hint: "Fewer: quicker to the touch. More: smoother."; now: plane.picturesAhead; lo: 1; hi: 12; onPicked: plane.command(17, value) }
            Slide { objectName: "voiceVolume"; width: parent.width; height: 82; name: "Voice volume"; hint: "Directions, assistant"; now: plane.voiceVolume; lo: 50; hi: 300; by: 5; onPicked: plane.command(23, value) }
            Card {                                 // these lines in one card: with a card for each, the page with a live map of one's own size did not fit
                width: parent.width; height: three.height
                Column {
                    id: three
                    width: parent.width
                    Choice { objectName: "keepRadio"; visible: plane.oldUnit30 === 0; width: parent.width; height: 54; name: "Car audio"; values: [0, 1, 2]; texts: ["Stops", "Stays on", "Car's own"]; now: plane.keepRadio; onPicked: plane.command(35, value) }
                    Choice { objectName: "radioButton"; visible: plane.oldUnit30 === 0 && plane.keepRadio > 0; width: parent.width; height: 54; name: "Radio button"; values: [0, 1]; texts: ["Off", "On"]; now: plane.radioButton; onPicked: plane.command(44, value) }
                    Choice { objectName: "voiceSource"; visible: plane.oldUnit30 === 0; width: parent.width; height: 54; name: "Voice channel"; values: [0, 1]; texts: ["With music", plane.voiceLater && plane.voiceSource ? "At next start" : "Car's own"]; now: plane.voiceSource; onPicked: plane.command(22, value) }
                    Choice { objectName: "micClaim"; visible: plane.oldUnit30 === 0; width: parent.width; height: 54; name: "Mic channel"; values: [0, 1]; texts: ["Shared", "Car's own"]; now: plane.micClaim; onPicked: plane.command(37, value) }
                    Choice { objectName: "callsQuiet"; width: parent.width; height: 54; name: "Call warning"; values: [1, 0]; texts: ["Off", "On"]; now: plane.callsQuiet; onPicked: plane.command(40, value) }
                    Choice { objectName: "carPosition"; visible: plane.oldUnit30 === 0; width: parent.width; height: 60; name: "Position"; values: [0, 1]; texts: ["Phone", "Car"]; now: plane.carPosition; onPicked: { if (value !== now) { plane.command(28, value); plane.askAnew(); } } }
                }
            }
            Text { text: plane.tr("Driver display"); color: plane.soft; font.pixelSize: 27 }
            Card {
                objectName: "turnPictures"; width: parent.width; height: 72
                Choice { width: parent.width; height: 72; name: "Roundabouts"; values: [0, 1]; texts: ["Drawn here", "App's picture"]; now: plane.turnPictures; onPicked: plane.command(24, value) }
            }
            Card {
                objectName: "mapSmooth"; visible: plane.oldUnit30 === 1 && rows.mapped
                width: parent.width; height: 88
                Choice { width: parent.width; height: 88; name: "Map motion"; values: [0, 1]; texts: ["Off", "Smooth"]; now: plane.mapSmooth; onPicked: { if (value !== now) { plane.command(32, value); plane.askAnew(); } } }
            }
            Card {                                 // the live map: as the car has it, all of what the unit sends, or a picture of one's own size
                objectName: "liveMap"; visible: rows.mapped
                width: parent.width; height: plane.mapArea === 3 ? 72 + 72 : 72
                Choice { width: parent.width; height: 72; name: "Live map"; values: [0, 2, 3]; texts: ["Standard", "Full", "Custom"]; now: plane.mapArea === 1 ? 0 : plane.mapArea; onPicked: plane.command(18, value) }
                Item {
                    visible: plane.mapArea === 3
                    y: 72 + 4; width: parent.width; height: 68
                    Text { x: 24; height: 64; verticalAlignment: Text.AlignVCenter; text: plane.tr("Resolution"); color: plane.ink; font.pixelSize: 27 }
                    Rectangle {
                        objectName: "mapSize"
                        anchors.right: parent.right; anchors.rightMargin: 16
                        width: 480; height: 64; radius: 32; color: plane.back
                        Text { anchors.centerIn: parent; text: plane.mapWidth > 0 && plane.mapHeight > 0 ? plane.mapWidth + " \u00d7 " + plane.mapHeight : plane.tr("Tap to enter"); color: plane.mapWidth > 0 && plane.mapHeight > 0 ? plane.ink : plane.soft; font.pixelSize: 26 }
                        MouseArea { anchors.fill: parent; onClicked: sizeKeys.open(plane.mapWidth, plane.mapHeight) }
                    }
                }
            }
        }
    }

    // ---- the keys for the live map's size, over all of it ----
    NumberKeys { id: sizeKeys; objectName: "sizeKeys"; x: plane.safeX; y: plane.safeY; width: plane.safeWidth; height: plane.safeHeight; onAccepted: { plane.command(19, w); plane.command(20, h) } }
    AddressKeys { id: addressKeys; objectName: "addressKeys"; x: plane.safeX; y: plane.safeY; width: plane.safeWidth; height: plane.safeHeight; onAccepted: { plane.command(38, first); plane.command(33, last) } }
}
