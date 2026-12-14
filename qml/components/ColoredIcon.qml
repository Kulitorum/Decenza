import QtQuick
import QtQuick.Controls

// Display-only tinted SVG, via Button's IconLabel; the parent handles clicks.
// Not `enabled: false`: Material dims disabled buttons to 38% opacity.
Button {
    id: root

    required property url source
    property alias iconWidth: root.icon.width
    property alias iconHeight: root.icon.height
    property alias iconColor: root.icon.color

    flat: true
    padding: 0
    topPadding: 0
    bottomPadding: 0
    leftPadding: 0
    rightPadding: 0
    topInset: 0
    bottomInset: 0
    leftInset: 0
    rightInset: 0
    focusPolicy: Qt.NoFocus
    display: Button.IconOnly
    icon.source: root.source
    background: Item {}
    Accessible.ignored: true

    // Absorb clicks so this doesn't act as a button
    MouseArea { anchors.fill: parent }
}
