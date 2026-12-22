import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Effects
import Decenza

// Gear button opening GraphOptionsDialog, for the shot detail, post-shot review and
// comparison pages.
Rectangle {
    id: optionsButton

    Layout.preferredWidth: Theme.scaled(36)
    Layout.preferredHeight: Theme.scaled(36)
    Layout.alignment: Qt.AlignVCenter
    radius: Theme.scaled(18)
    // Tinted while advanced curves are on, so the state is glanceable.
    color: Settings.graph.advancedMode ? Theme.accentColor : Theme.cardBackgroundColor
    border.color: Theme.borderColor
    border.width: Theme.scaled(1)

    Accessible.ignored: true

    Image {
        anchors.centerIn: parent
        source: "qrc:/icons/settings.svg"
        sourceSize.width: Theme.scaled(18)
        sourceSize.height: Theme.scaled(18)

        layer.enabled: true
        layer.smooth: true
        layer.effect: MultiEffect {
            colorization: 1.0
            colorizationColor: Settings.graph.advancedMode ? Theme.textOnFill(Theme.accentColor) : Theme.textColor
        }
    }

    AccessibleMouseArea {
        anchors.fill: parent
        accessibleName: TranslationManager.translate("graph.options.open", "Graph options")
        accessibleItem: optionsButton
        accessibleRole: Accessible.Button
        onAccessibleClicked: optionsMenu.open()
    }

    GraphOptionsDialog {
        id: optionsMenu
        parent: Overlay.overlay
    }
}
