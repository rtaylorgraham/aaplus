import QtQuick 2.0

// a card with a whole number set between lo and hi by - and +. It is told the new value at once.
Card {
    id: me
    property string name: ""
    property string hint: ""
    property int now: 0
    property int lo: 1
    property int hi: 12
    signal picked(int value)
    Column {
        anchors { left: parent.left; leftMargin: 24; right: steps.left; rightMargin: 16; verticalCenter: parent.verticalCenter }
        spacing: 2
        Text { width: parent.width; elide: Text.ElideRight; text: plane.tr(me.name); color: plane.ink; font.pixelSize: 27 }
        Text { width: parent.width; wrapMode: Text.WordWrap; text: plane.tr(me.hint); color: plane.soft; font.pixelSize: 21; visible: me.hint !== "" }
    }
    Row {
        id: steps
        anchors { right: parent.right; rightMargin: 20; verticalCenter: parent.verticalCenter }
        spacing: 14
        Rectangle {
            width: 60; height: 60; radius: 30; color: plane.back
            Rectangle { anchors.fill: parent; radius: 30; color: plane.overTonal; opacity: down.pressed ? 0.14 : 0 }
            Text { anchors.centerIn: parent; text: "\u2212"; color: me.now > me.lo ? plane.ink : plane.line; font.pixelSize: 34 }
            MouseArea { id: down; anchors.fill: parent; onClicked: if (me.now > me.lo) me.picked(me.now - 1) }
        }
        Text { width: 40; height: 60; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; text: me.now; color: plane.ink; font.pixelSize: 30 }
        Rectangle {
            width: 60; height: 60; radius: 30; color: plane.back
            Rectangle { anchors.fill: parent; radius: 30; color: plane.overTonal; opacity: up.pressed ? 0.14 : 0 }
            Text { anchors.centerIn: parent; text: "+"; color: me.now < me.hi ? plane.ink : plane.line; font.pixelSize: 32 }
            MouseArea { id: up; anchors.fill: parent; onClicked: if (me.now < me.hi) me.picked(me.now + 1) }
        }
    }
}
