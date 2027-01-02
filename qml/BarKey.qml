import QtQuick 2.0

// a button in the phone's own bar, in the small view. It takes the whole height of the bar
Item {
    id: me
    property string sign: ""
    signal hit()
    width: plane.knobSize; height: plane.barHeight
    Rectangle { x: 0; y: 9; width: parent.width; height: parent.height - 18; radius: 15; color: area.pressed ? "#4a4d57" : "#262830" }
    Image { anchors.centerIn: parent; width: 40; height: 40; smooth: true; source: "icons/" + me.sign + ".png" }
    MouseArea { id: area; anchors { fill: parent; leftMargin: -3; rightMargin: -3 } onClicked: me.hit() }
}
