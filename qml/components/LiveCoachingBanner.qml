import QtQuick
import QtQuick.Layouts
import Decenza

// Visual only. A cue STAYS UP until the next one replaces it or the coach clears it
// on phase exit: cues are easy to miss if they self-dismiss. Voice is the coach's own
// speakRequested (wired to AccessibilityManager::announceCoaching in main.cpp), so
// audio works with this banner disabled.
Item {
    id: banner

    // Any service with cueText / cueSeverity / cueActive (LiveSteamCoach on the steam page).
    property var coach: null

    // Not `enabled`, which would shadow Item.enabled.
    property bool coachEnabled: true

    readonly property bool shouldShow: coachEnabled
                                       && coach
                                       && coach.cueActive

    function severityColor(severity) {
        if (severity === "positive") return Theme.successColor
        if (severity === "caution") return Theme.warningColor
        return Theme.textColor  // "info"
    }

    // No explicit height binding: the steam-page mount is a ColumnLayout,
    // which manages the item's height — `visible` (via the fade) is what
    // inserts/removes the banner from the layout.
    implicitHeight: pill.height
    visible: opacity > 0.01
    opacity: shouldShow ? 1.0 : 0.0
    Behavior on opacity { NumberAnimation { duration: 220 } }

    Accessible.role: Accessible.StaticText
    Accessible.name: coach ? coach.cueText : ""

    Rectangle {
        id: pill
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.min(parent.width, cueRow.implicitWidth + Theme.spacingMedium * 2)
        height: cueRow.implicitHeight + Theme.spacingSmall * 2
        radius: Theme.cardRadius
        color: Qt.darker(Theme.surfaceColor, 1.15)
        border.width: Theme.scaled(2)
        border.color: banner.severityColor(banner.coach ? banner.coach.cueSeverity : "info")

        RowLayout {
            id: cueRow
            anchors.centerIn: parent
            spacing: Theme.spacingSmall

            // Severity dot.
            Rectangle {
                Layout.alignment: Qt.AlignVCenter
                Layout.preferredWidth: Theme.scaled(10)
                Layout.preferredHeight: Theme.scaled(10)
                radius: width / 2
                color: banner.severityColor(banner.coach ? banner.coach.cueSeverity : "info")
                Accessible.ignored: true
            }

            Text {
                id: cueLabel
                Layout.alignment: Qt.AlignVCenter
                text: banner.coach ? banner.coach.cueText : ""
                color: Theme.textColor
                font.family: Theme.bodyFont.family
                font.pixelSize: Theme.bodyFont.pixelSize
                font.weight: Font.Medium
                elide: Text.ElideRight
                Accessible.ignored: true  // banner-level Accessible.name carries it
            }
        }
    }
}
