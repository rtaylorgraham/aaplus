import QtQuick 2.0

// the strip above the small view, where the unit takes the touches: the next turn, else the song, else the app's name. It looks as the unit's own tiles do
// (sizes and colours measured on an IHU 3.2): a cell of 160 points with the picture, and two lines beside it. While these pages show the turn and the song
// themselves, it is the name.
Rectangle {
    id: me
    property int what: !plane.showing ? 0 : plane.guiding === 1 ? 1 : plane.songTitle !== "" ? 2 : 0
    property bool known: plane.sign > 0 && plane.sign < 17      // which turn it is: the phone does not always say
    property string first: what === 1 ? (plane.distance !== "" ? plane.distance : plane.turn) : what === 2 ? plane.songTitle : "Android Auto+"
    property string second: what === 1 ? (plane.distance !== "" ? plane.turn : "") : what === 2 ? plane.songArtist : plane.phone
    gradient: Gradient { GradientStop { position: 0; color: "#1b1b1b" } GradientStop { position: 0.4; color: "#000000" } }
    Item {
        id: picture
        width: 160; height: parent.height; clip: true
        property int lower: plane.coverFull === 1 ? 24 : 0      // the sign for full screen is above them
        Rectangle { visible: !cover.visible; anchors.centerIn: parent; width: parent.height; height: parent.width; rotation: -90      // from left to right
                    gradient: Gradient { GradientStop { position: 0; color: "#4f5458" } GradientStop { position: 1; color: "#292929" } } }
        Image { objectName: "bannerSign"; visible: me.what === 1 && me.known; anchors.centerIn: parent; anchors.verticalCenterOffset: picture.lower; width: 112; height: 112; smooth: true; source: "icons/sign" + (me.known ? plane.sign : 1) + ".png" }
        Image { id: cover; objectName: "bannerCover"; visible: me.what === 2 && status === Image.Ready; anchors.fill: parent; smooth: true; cache: false; fillMode: Image.PreserveAspectCrop
                sourceSize.width: 192; sourceSize.height: 192; source: plane.cover === "" ? "" : "file://" + plane.cover.replace(/\\/g, "/") }
        Image { visible: !(me.what === 1 && me.known) && !cover.visible; anchors.centerIn: parent; anchors.verticalCenterOffset: picture.lower; width: picture.lower ? 112 : 140; height: width; smooth: true; source: "icons/app.png" }
        Rectangle {                                // a tap on the picture opens full screen: the car takes it and tells the program. At the top, as the car takes it in the upper 160 points only: below them it closes the tile
            objectName: "bannerFull"; visible: plane.coverFull === 1; x: parent.width - width - 7; y: 7; width: 50; height: 50; radius: 12; color: "#e0262830"
            Image { anchors.centerIn: parent; width: 36; height: 36; smooth: true; source: "icons/full.png" }
        }
    }
    Column {
        anchors { left: picture.right; leftMargin: 16; right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
        Text { objectName: "bannerFirst"; width: parent.width; elide: Text.ElideRight; text: me.first; textFormat: Text.PlainText; color: "#ffffff"; font.pixelSize: text.length > 24 ? 36 : 44 }
        Text { objectName: "bannerSecond"; width: parent.width; visible: text !== ""; elide: Text.ElideRight; text: me.second; textFormat: Text.PlainText; color: plane.ink; font.pixelSize: 32 }
    }
    Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 1; color: "#3c3c3c" }
}
