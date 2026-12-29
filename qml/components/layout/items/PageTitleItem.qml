import QtQuick
import QtQuick.Layouts
import Decenza

LayoutWidgetItem {
    id: root

    // Not off the window root: `Window.window` is a QQuickWindow, which does not declare it.
    readonly property string pageTitle: Theme.currentPageTitle

    // Gates the long-press-to-Settings hatch to Idle (#1586). From Theme, because this
    // status-bar widget is not a child of any page.
    readonly property bool onIdlePage: Theme.currentPageObjectName === "idlePage"

    // "" means no particular tab.
    function openSettings() {
        AppShell.settingsRequested("")
    }

    implicitWidth: isCompact ? compactContent.implicitWidth : fullContent.implicitWidth
    implicitHeight: isCompact ? compactContent.implicitHeight : fullContent.implicitHeight

    Accessible.role: Accessible.StaticText
    Accessible.name: root.pageTitle
    Accessible.focusable: root.pageTitle.length > 0
    // While the long-press hatch is live it carries this title, which would otherwise be announced twice.
    Accessible.ignored: root.isCompact && root.onIdlePage

    // --- COMPACT MODE (status bar rendering) ---
    Item {
        id: compactContent
        visible: root.isCompact
        anchors.fill: parent
        implicitWidth: compactRow.implicitWidth
        implicitHeight: compactRow.implicitHeight

        Row {
            id: compactRow
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.spacingSmall

            Text {
                text: root.pageTitle
                color: DE1Device.simulationMode ? Theme.simulationIndicatorColor : Theme.textColor
                font.pixelSize: Theme.scaled(20)
                font.bold: true
                elide: Text.ElideRight
                Accessible.ignored: true
            }

            Text {
                text: TranslationManager.translate("pageTitle.subStateSeparator", "- ") + DE1Device.subStateString
                color: Theme.textSecondaryColor
                font: Theme.bodyFont
                // The descale steps have only code names; the page shows them in words.
                visible: MachineState.isFlowing && MachineState.phase !== MachineState.Phase.Descaling
                Accessible.ignored: true
            }
        }

        // Escape hatch: long-press the Idle page title to open Settings, for a user whose
        // overflowed bottom bar pushed the Settings widget off screen (#1586). A short tap does
        // nothing, so it cannot fire by accident. Compact rendering only, so this narrows #1586
        // rather than closing it. Stays in the accessibility tree (ACCESSIBILITY.md rules 1 and 2).
        AccessibleTapHandler {
            anchors.fill: parent
            enabled: root.onIdlePage
            visible: root.onIdlePage
            supportLongPress: true
            accessibleName: root.pageTitle
            accessibleDescription: TranslationManager.translate(
                "pageTitle.accessible.longPressSettings",
                "Long-press to open Settings")
            // A plain click does nothing, so no pointing-hand cursor.
            cursorShape: Qt.ArrowCursor
            onAccessibleLongPressed: root.openSettings()
            onAccessibleClicked: {
                // Fires on an ordinary short tap too, so only a screen-reader activation
                // opens Settings: AT users cannot long-press.
                if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled)
                    root.openSettings()
            }
        }
    }

    // --- FULL MODE (center rendering) ---
    Item {
        id: fullContent
        visible: !root.isCompact
        anchors.fill: parent
        implicitWidth: fullColumn.implicitWidth
        implicitHeight: fullColumn.implicitHeight

        ColumnLayout {
            id: fullColumn
            anchors.centerIn: parent
            spacing: Theme.spacingSmall

            Text {
                Layout.alignment: Qt.AlignHCenter
                Layout.maximumWidth: root.width
                text: root.pageTitle
                color: DE1Device.simulationMode ? Theme.simulationIndicatorColor : Theme.textColor
                font: Theme.valueFont
                elide: Text.ElideRight
                Accessible.ignored: true
            }

            Text {
                Layout.alignment: Qt.AlignHCenter
                text: TranslationManager.translate("pageTitle.pageTitle", "Page Title")
                color: Theme.textSecondaryColor
                font: Theme.labelFont
                Accessible.ignored: true
            }
        }
    }
}
