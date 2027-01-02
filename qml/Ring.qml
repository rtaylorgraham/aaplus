import QtQuick 2.0

// the app's logo in a ring that is split into seven parts, one for each step of the connection. They fill as it goes on, in the logo's own colour, and
// when all are full the ring turns green and a wave goes out from it once: Android Auto comes
Item {
    id: me
    property real k: 1                             // how large: 1 is 420 points
    property int reached: 0                        // so many steps are done, 0 to 7
    property bool going: false                     // the next one is under way
    property bool failed: false
    property bool done: reached > 6
    property real filled: reached                  // the same, on its way there: steps that come at once still fill one after the other
    Behavior on filled { NumberAnimation { duration: 380; easing.type: Easing.OutCubic } }
    width: 420 * k; height: 420 * k
    onDoneChanged: { if (done && visible) arrival.restart(); }

    Image {
        id: wave
        anchors.fill: parent; smooth: true; source: "icons/wave.png"; opacity: 0
        SequentialAnimation {
            id: arrival
            NumberAnimation { target: wave; property: "scale"; from: 1; to: 1; duration: 1 }
            NumberAnimation { target: wave; property: "opacity"; from: 0; to: 0.7; duration: 120 }
            NumberAnimation { target: wave; property: "scale"; from: 1; to: 1.45; duration: 700; easing.type: Easing.OutCubic }
        }
        NumberAnimation on opacity { id: fade; running: arrival.running; from: 0.7; to: 0; duration: 820; easing.type: Easing.InQuad }
    }
    Image {
        objectName: "ringLogo"
        anchors.centerIn: parent; width: 216 * me.k; height: width; smooth: true; source: "icons/logo.png"
        scale: me.done ? 1.06 : 1
        Behavior on scale { NumberAnimation { duration: 420; easing.type: Easing.OutBack } }
    }
    Repeater {
        model: 7
        Item {
            id: part
            anchors.fill: parent; rotation: index * 360 / 7
            property real lit: Math.max(0, Math.min(1, me.filled - index))
            property bool here: me.going && !me.failed && index === me.reached
            property bool broken: me.failed && index === Math.min(6, me.reached)
            opacity: 0                              // they come one after the other as the page opens
            SequentialAnimation on opacity {
                NumberAnimation { from: 0; to: 0; duration: 40 + index * 55 }
                NumberAnimation { from: 0; to: 1; duration: 260; easing.type: Easing.OutCubic }
            }
            Image { anchors.fill: parent; smooth: true; source: "icons/seg-off.png" }
            Image {                                // the one that is under way
                id: glow
                anchors.fill: parent; smooth: true; source: "icons/seg-on.png"; opacity: 0
                SequentialAnimation on opacity {
                    running: part.here && me.visible; loops: Animation.Infinite
                    onRunningChanged: { if (!running) glow.opacity = 0; }
                    NumberAnimation { from: 0.1; to: 0.75; duration: 650; easing.type: Easing.InOutQuad }
                    NumberAnimation { from: 0.75; to: 0.1; duration: 650; easing.type: Easing.InOutQuad }
                }
            }
            Image { anchors.fill: parent; smooth: true; source: "icons/seg-on.png"; opacity: me.done ? 0 : part.lit; Behavior on opacity { NumberAnimation { duration: 300 } } }
            Image { objectName: "ringDone" + index; anchors.fill: parent; smooth: true; source: "icons/seg-done.png"; opacity: me.done ? 1 : 0; Behavior on opacity { NumberAnimation { duration: 260 + index * 50 } } }
            Image { anchors.fill: parent; smooth: true; source: "icons/seg-bad.png"; visible: part.broken }
        }
    }
}
