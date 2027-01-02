import QtQuick 2.0

// keys for the address of the car's hotspot, over the whole page: twelve digits, 0 to 9 and A to F, as six pairs. Drawn here as NumberKeys is.
Rectangle {
    id: kb
    visible: false
    color: plane.back
    property string typed: ""                      // the digits alone
    property bool had: false                       // one is there already, and can be taken away
    property bool good: typed.length === 12 && "02468ACE".indexOf(typed.charAt(1)) >= 0 && typed !== "000000000000"
    signal accepted(int first, int last)           // three pairs each
    function pairs(s) { var o = ""; for (var i = 0; i < 12; i++) o += (i > 0 && i % 2 === 0 ? ":" : "") + (i < s.length ? s.charAt(i) : "\u2013"); return o }
    function open(now) { typed = now.split(":").join(""); had = typed !== ""; visible = true }
    function press(k) { if (k === "Del") typed = typed.slice(0, -1); else if (typed.length < 12) typed += k }
    MouseArea { anchors.fill: parent }             // nothing leaks through to the page behind
    Column {
        x: 24; width: parent.width - 48; spacing: 12
        anchors.verticalCenter: parent.verticalCenter
        Text { width: parent.width; wrapMode: Text.WordWrap; color: plane.soft; font.pixelSize: 22; textFormat: Text.PlainText
               text: "The address (BSSID) of the car's Wi-Fi hotspot, needed once for Android Auto without a cable. A Wi-Fi analyser app on a phone shows it beside the hotspot's name." }
        Rectangle {
            width: parent.width; height: 84; radius: 16; color: plane.card
            Text { objectName: "addressTyped"; anchors.centerIn: parent; text: kb.pairs(kb.typed); color: kb.typed !== "" ? plane.ink : plane.line; font.pixelSize: 38 }
        }
        Repeater {
            model: [["1", "2", "3", "A"], ["4", "5", "6", "B"], ["7", "8", "9", "C"], ["0", "F", "E", "D"]]
            Row {
                property variant keys: modelData
                spacing: 10
                Repeater {
                    model: parent.keys
                    Rectangle {
                        width: (kb.width - 48 - 30) / 4; height: 76; radius: 16; color: plane.card
                        Rectangle { anchors.fill: parent; radius: 16; color: plane.overTonal; opacity: hit.pressed ? 0.14 : 0 }
                        Text { anchors.centerIn: parent; text: modelData; color: plane.ink; font.pixelSize: 34 }
                        MouseArea { id: hit; anchors.fill: parent; onClicked: kb.press(modelData) }
                    }
                }
            }
        }
        Row {
            spacing: 12
            Press { width: (kb.width - 48 - 12) / 2; label: "Delete"; onHit: kb.press("Del") }
            Press { width: (kb.width - 48 - 12) / 2; label: "Remove address"; opacity: kb.had ? 1 : 0.4; onHit: if (kb.had) { kb.visible = false; kb.accepted(0, 0) } }
        }
        Row {
            spacing: 12
            Press { width: (kb.width - 48 - 12) / 2; label: "Cancel"; onHit: kb.visible = false }
            Press { width: (kb.width - 48 - 12) / 2; label: "Save"; strong: true; opacity: kb.good ? 1 : 0.4; onHit: if (kb.good) { kb.visible = false; kb.accepted(parseInt(kb.typed.slice(0, 6), 16), parseInt(kb.typed.slice(6), 16)) } }
        }
    }
}
