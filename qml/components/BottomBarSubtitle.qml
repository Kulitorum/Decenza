import QtQuick
import QtQuick.Layouts
import Decenza

// Profile name + date subtitle in a BottomBar's leftContent slot, beside the title.
// Width is capped by a share of the page and by what the bar has left after its title
// and buttons, so a long profile name elides instead of pushing the buttons off-screen.
ColumnLayout {
    id: root

    required property BottomBar bar
    // Its width sets the proportional cap.
    required property Item page

    property string primaryText: ""
    property string secondaryText: ""

    property real widthFraction: 0.3

    readonly property real _maxTextWidth:
        Math.min(root.page.width * root.widthFraction, root.bar.leftContentMaxWidth)

    visible: primaryText !== ""
    spacing: 0
    Layout.alignment: Qt.AlignVCenter

    Accessible.role: Accessible.StaticText
    Accessible.name: root.primaryText + (root.secondaryText !== "" ? ", " + root.secondaryText : "")
    // Accessible.focusable alone leaves the item unreachable by keyboard Tab
    // (ACCESSIBILITY.md).
    Accessible.focusable: true
    activeFocusOnTab: true

    Text {
        text: root.primaryText
        font: Theme.labelFont
        // Not Theme.textColor: under a background preset textColor is derived from the
        // PAGE, while the bar is a different surface.
        color: root.bar.contentColor
        elide: Text.ElideRight
        Layout.maximumWidth: root._maxTextWidth
        Accessible.ignored: true
    }

    Text {
        text: root.secondaryText
        font: Theme.captionFont
        // Softened contentColor rather than textSecondaryColor, for the same reason.
        color: Qt.rgba(root.bar.contentColor.r, root.bar.contentColor.g, root.bar.contentColor.b, 0.7)
        elide: Text.ElideRight
        Layout.maximumWidth: root._maxTextWidth
        Accessible.ignored: true
    }
}
