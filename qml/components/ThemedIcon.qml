// `layer.effect` declares an inline component, so ids from this file are not statically
// resolvable inside it without this pragma. No delegate in this file takes model roles,
// so no `required property` is needed — see PresetPillRow.qml for the case that does.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Effects
import Decenza

// The project's SVG icons have hardcoded white strokes, invisible on light
// backgrounds, so this recolours them. Bundled emoji keep their own colours, so a source
// from Theme.emojiToImage() can be either.

Item {
    id: root

    property alias source: img.source
    property int iconSize: Theme.scaled(24)
    property color color: Theme.iconColor
    // Emoji come from the host, not qrc, in the web client, so match the icons instead.
    readonly property bool isProjectIcon: source.toString().startsWith("qrc:/icons/")

    implicitWidth: iconSize
    implicitHeight: iconSize

    Image {
        id: img
        anchors.centerIn: parent
        sourceSize.width: root.iconSize
        sourceSize.height: root.iconSize
        layer.enabled: root.isProjectIcon
        layer.smooth: true
        layer.effect: MultiEffect {
            colorization: 1.0
            colorizationColor: root.color
        }
    }
}
