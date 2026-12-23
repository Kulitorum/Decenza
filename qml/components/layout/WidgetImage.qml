import QtQuick

// A Custom widget's own picture, at a given height and its natural width. Narrower than
// that, it shrinks to fit. Never recoloured, unlike ThemedIcon.
Item {
    id: root

    property alias source: img.source
    property real imageHeight: 0

    implicitHeight: imageHeight
    implicitWidth: img.implicitHeight > 0 ? imageHeight * img.implicitWidth / img.implicitHeight : 0

    Image {
        id: img
        anchors.fill: parent
        fillMode: Image.PreserveAspectFit
        mipmap: true
        Accessible.ignored: true
    }
}
