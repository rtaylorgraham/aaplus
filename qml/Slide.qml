import QtQuick 2.0

// a card with a value in percent, from lo to hi (0 to 100 as it comes) in steps of `by`, set by a finger anywhere along its track. It is told when the finger is lifted
Card {
    id: me
    property string name: ""
    property string hint: ""
    property int now: 0
    property int drag: 0
    property int lo: 0
    property int hi: 100
    property int by: 1
    property real part: Math.max(0, Math.min(1, (shown - lo) / (hi - lo)))      // how far along the track
    property int shown: area.pressed ? drag : now
    signal picked(int value)
    Column {
        anchors { left: parent.left; leftMargin: 24; verticalCenter: parent.verticalCenter }
        spacing: 2
        Text { text: plane.tr(me.name); color: plane.ink; font.pixelSize: 27 }
        Text { objectName: me.objectName + "Hint"; text: plane.tr(me.hint); color: plane.soft; font.pixelSize: 21 }
    }
    Item {
        id: track
        objectName: me.objectName + "Track"
        anchors { left: parent.left; leftMargin: 272; right: parent.right; rightMargin: 124; top: parent.top; bottom: parent.bottom }
        Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 12; radius: 6; color: plane.line }
        Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width * me.part; height: 12; radius: 6; color: plane.primary }
        Rectangle { x: parent.width * me.part - width / 2; anchors.verticalCenter: parent.verticalCenter; width: area.pressed ? 46 : 38; height: width; radius: width / 2; color: plane.primary }
    }
    Text { objectName: me.objectName + "Value"; anchors { right: parent.right; rightMargin: 24; verticalCenter: parent.verticalCenter } text: me.shown + "%"; color: plane.ink; font.pixelSize: 27 }
    MouseArea {
        id: area
        anchors { fill: track; leftMargin: -22; rightMargin: -22 }
        function follow(x) { var v = me.lo + (x - 22) * (me.hi - me.lo) / Math.max(1, track.width); me.drag = Math.max(me.lo, Math.min(me.hi, Math.round(v / me.by) * me.by)); }
        onPressed: follow(mouse.x)
        onPositionChanged: follow(mouse.x)
        onReleased: { if (me.drag !== me.now) me.picked(me.drag); }
    }
}
