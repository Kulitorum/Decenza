import QtQuick
import QtQuick.Layouts
import Decenza

// A bordered pill in the post-shot review header (Read TDS, milk weigh, save as recipe),
// drawn at the size of the quality-badge chips beside it. The tap area keeps the full
// touch-target height. The label is Accessible.ignored, so anything a screen reader must
// hear goes in accessibleName.
Item {
    id: root

    property alias text: label.text
    required property string accessibleName
    property bool highlighted: false
    property bool supportLongPress: false
    // An accessory's battery, shown after the label when 0-100.
    property int batteryLevel: -1
    property bool batteryCharging: false
    // The battery's spoken form, for accessibleName; empty when no battery shows.
    readonly property alias batterySpokenText: battery.spokenText

    signal clicked()
    signal longPressed()
    signal increaseRequested()   // screen-reader increase action

    // Content-driven, with a floor so a short label does not make the pill jump.
    // From implicit sizes only: the label's width is clamped to this one, so deriving
    // this from the laid-out row would let a narrow first pass elide the label to "…".
    Layout.preferredWidth: Math.min(Theme.touchTargetMin * 4, Math.max(Theme.touchTargetMin * 2,
        label.implicitWidth + (battery.visible ? battery.implicitWidth + content.spacing : 0)
        + 2 * Theme.spacingMedium))
    Layout.preferredHeight: Theme.touchTargetMin
    Layout.alignment: Qt.AlignVCenter
    Accessible.ignored: true

    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        width: parent.width
        height: Theme.chipHeight
        radius: height / 2
        color: Theme.cardBackgroundColor
        border.width: root.highlighted ? 2 : 1
        border.color: root.highlighted ? Theme.primaryColor : Theme.textSecondaryColor

        Row {
            id: content
            anchors.centerIn: parent
            spacing: Theme.scaled(6)

            Text {
                id: label
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, root.width - 2 * Theme.spacingMedium
                                - (battery.visible ? battery.width + content.spacing : 0))
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                color: Theme.textColor
                font: Theme.captionFont
                Accessible.ignored: true
            }

            BatteryLevelIndicator {
                id: battery
                anchors.verticalCenter: parent.verticalCenter
                level: root.batteryLevel
                charging: root.batteryCharging
                textPixelSize: Theme.captionFont.pixelSize
                Accessible.ignored: true
            }
        }
    }

    AccessibleMouseArea {
        anchors.fill: parent
        accessibleName: root.accessibleName
        accessibleItem: root
        enabled: root.enabled
        supportLongPress: root.supportLongPress
        onAccessibleClicked: root.clicked()
        onAccessibleLongPressed: root.longPressed()
        Accessible.onIncreaseAction: root.increaseRequested()
    }
}
