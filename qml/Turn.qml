import QtQuick 2.0

// the next turn: its sign, how far, and what to do
Item {
    id: me
    property int large: 48
    Rectangle {
        id: shield
        width: height; height: Math.min(parent.height, 132); radius: 24; color: plane.chosen; anchors.verticalCenter: parent.verticalCenter
        visible: plane.sign > 0 && plane.sign < 17      // the phone does not always say which turn it is
        Image { objectName: "turnSign"; anchors.centerIn: parent; width: 96; height: 96; source: "icons/sign" + (shield.visible ? plane.sign : 1) + ".png" }
    }
    Column {
        anchors { left: shield.visible ? shield.right : parent.left; leftMargin: shield.visible ? 24 : 0; right: parent.right; verticalCenter: parent.verticalCenter }
        Text { width: parent.width; visible: text !== ""; fontSizeMode: Text.HorizontalFit; minimumPixelSize: 26; elide: Text.ElideRight; text: plane.distance; textFormat: Text.PlainText; color: plane.ink; font.pixelSize: me.large }
        Text { width: parent.width; wrapMode: Text.WordWrap; maximumLineCount: 2; elide: Text.ElideRight; text: plane.turn; textFormat: Text.PlainText; color: plane.soft; font.pixelSize: 28 }
    }
}
