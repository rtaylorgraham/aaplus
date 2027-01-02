import QtQuick 2.0

// keys for a size, over the whole page: a width and a height, each in its own field. The unit has no keyboard of its own, so it is drawn
// here, as the Store draws its one.
Rectangle {
    id: kb
    visible: false
    color: plane.back
    property string wide: ""                       // as typed
    property string high: ""
    property int field: 1                          // which of the two the keys write: 1 the width, 2 the height
    property int w: fits(wide)                     // what they say, 0 while it is no size
    property int h: fits(high)
    signal accepted(int w, int h)
    function fits(s) { var v = s === "" ? 0 : parseInt(s, 10); return v >= 200 && v <= 3840 ? v : 0 }
    function open(w0, h0) { wide = w0 > 0 ? "" + w0 : ""; high = h0 > 0 ? "" + h0 : ""; field = 1; visible = true }
    function press(k) {
        var s = field === 1 ? wide : high
        if (k === "Next") { field = 3 - field; return }
        if (k === "Del") s = s.slice(0, -1)
        else if (s.length < 4 && !(s === "" && k === "0")) s += k
        if (field === 1) wide = s; else high = s
    }
    MouseArea { anchors.fill: parent }             // nothing leaks through to the page behind
    Column {
        x: 24; width: parent.width - 48; spacing: 14
        anchors.verticalCenter: parent.verticalCenter
        Row {
            spacing: 14
            Repeater {
                model: 2
                Row {
                    spacing: 14
                    Text { visible: index === 1; width: 30; height: 84; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; text: "\u00d7"; color: plane.soft; font.pixelSize: 34 }
                    Rectangle {
                        objectName: index === 0 ? "keysWidth" : "keysHeight"
                        property string now: index === 0 ? kb.wide : kb.high
                        width: (kb.width - 48 - 58) / 2; height: 84; radius: 16; color: plane.card
                        border.width: kb.field === index + 1 ? 3 : 0; border.color: plane.chosen
                        Text { anchors.centerIn: parent; text: parent.now !== "" ? parent.now : plane.tr(index === 0 ? "Width" : "Height"); color: parent.now !== "" ? plane.ink : plane.line; font.pixelSize: 34 }
                        MouseArea { anchors.fill: parent; onClicked: kb.field = index + 1 }
                    }
                }
            }
        }
        Repeater {
            model: [["1", "2", "3"], ["4", "5", "6"], ["7", "8", "9"], ["Next", "0", "Del"]]
            Row {
                property variant keys: modelData
                spacing: 10
                Repeater {
                    model: parent.keys
                    Rectangle {
                        width: (kb.width - 48 - 20) / 3; height: 84; radius: 16; color: plane.card
                        Rectangle { anchors.fill: parent; radius: 16; color: plane.overTonal; opacity: hit.pressed ? 0.14 : 0 }
                        Text { anchors.centerIn: parent; text: plane.tr(modelData); color: plane.ink; font.pixelSize: modelData.length > 1 ? 26 : 34 }
                        MouseArea { id: hit; anchors.fill: parent; onClicked: kb.press(modelData) }
                    }
                }
            }
        }
        Row {
            spacing: 12
            Press { width: (kb.width - 48 - 12) / 2; label: "Cancel"; onHit: kb.visible = false }
            Press { width: (kb.width - 48 - 12) / 2; label: "Save"; strong: true; opacity: kb.w > 0 && kb.h > 0 ? 1 : 0.4; onHit: if (kb.w > 0 && kb.h > 0) { kb.visible = false; kb.accepted(kb.w, kb.h) } }
        }
        Text { text: plane.tr("200 to 3840 each"); color: plane.soft; font.pixelSize: 22 }
    }
}
