// `layer.effect` declares an inline component, so this file's ids are not statically
// resolvable inside it without this pragma. No delegate in this file takes an injected
// model role, so no `required property` is needed -- see ThemedIcon.qml for the same case.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Effects
import QtQuick.Window
import Decenza

// A bar button that opens a dropdown of pills: the base of the seven idle-mode widgets.
// Compact (bar) rendering only: full-size placements of these types compile to CustomItem
// in LayoutItemDelegate (isCompiled), so no full-mode rendering lives here.
LayoutWidgetItem {
    id: root

    // The IdlePage preset row this button stands for; it highlights while that row shows.
    property string presetMode
    property url iconSource
    // Set as literal TranslationManager.translate() calls, which the string scan finds.
    property string label
    property string hint
    // A machine operation: dimmed, and taps refused, while the DE1 cannot take a command.
    property bool needsMachine: false

    property alias popupContent: presetPopup.contentItem
    readonly property alias popup: presetPopup
    // Pages the dropdown's pills. Unused by a widget that does not page.
    readonly property PillPager pager: PillPager {}

    signal tapped()
    signal popupOpened()
    signal popupClosed()

    // `Window` is an ATTACHED property: read here on the item, because `root.Window.window`
    // from inside the popup is an attached lookup through an id that qmllint cannot see.
    readonly property var appWindow: Window.window

    property var idlePage: {
        var p = root.parent
        while (p) {
            if (p.objectName === "idlePage") return p
            p = p.parent
        }
        return null
    }

    // In compact mode a tap opens the popup instead of setting activePresetFunction.
    readonly property bool isActive:
        (idlePage ? idlePage.activePresetFunction : "") === presetMode || presetPopup.visible
    readonly property bool _enabled: !needsMachine || DE1Device.guiEnabled

    implicitWidth: compactContent.implicitWidth
    implicitHeight: compactContent.implicitHeight

    // The full-mode row is announced by IdlePage.onActivePresetFunctionChanged; this
    // popup bypasses that path, so it announces its own list.
    function announce(names: var, selectedName: string, noun: string): void {
        if (!AccessibilityManager.enabled || names.length === 0)
            return
        var text = names.length + " " + noun + ": " + names.join(", ")
        if (selectedName !== "")
            text += ". " + selectedName + " " + TranslationManager.translate("idle.accessible.isSelected", "is selected")
        AccessibilityManager.announce(text)
    }

    Item {
        id: compactContent
        visible: root.isCompact
        anchors.fill: parent
        implicitWidth: compactRow.implicitWidth + Theme.scaled(16)
        implicitHeight: Theme.bottomBarHeight

        RowLayout {
            id: compactRow
            anchors.centerIn: parent
            spacing: Theme.spacingSmall

            Image {
                source: root.iconSource
                sourceSize.height: Theme.scaled(20)
                fillMode: Image.PreserveAspectFit
                opacity: root._enabled ? 1.0 : 0.5
                Accessible.ignored: true
                layer.enabled: true
                layer.smooth: true
                layer.effect: MultiEffect {
                    colorization: 1.0
                    colorizationColor: root.isActive ? Theme.accentColor : Theme.textColor
                }
            }
            Text {
                text: root.label
                font: Theme.bodyFont
                color: !root._enabled ? Theme.textSecondaryColor
                       : (root.isActive ? Theme.accentColor : Theme.textColor)
                Accessible.ignored: true
            }
        }

        AccessibleTapHandler {
            anchors.fill: parent
            enabled: root._enabled
            supportLongPress: true
            supportDoubleClick: LayoutActions.hasGesture(root.modelData, "doubleclickAction")
            accessibleName: root.label
                            + (root.isActive ? ", " + TranslationManager.translate("accessibility.selected", "selected") : "")
            accessibleDescription: root.hint
            onAccessibleClicked: root.tapped()
            onAccessibleDoubleClicked: LayoutActions.runGestureOrReserved(root.modelData, "doubleclickAction", { idlePage: root.idlePage })
            onAccessibleLongPressed: LayoutActions.runGestureOrReserved(root.modelData, "longPressAction", { idlePage: root.idlePage })
        }
    }

    // Dialog, not Popup: its dialog role is what makes TalkBack/VoiceOver keep focus in the
    // pill list. dim:false and no header/footer keep it looking like a bare dropdown.
    DecenzaDialog {
        id: presetPopup
        modal: true
        dim: false
        header: null
        footer: null
        padding: Theme.spacingMedium
        closePolicy: Popup.CloseOnPressOutside

        // Open on the first (most recent) page.
        onAboutToShow: root.pager.pageIndex = 0
        onOpened: {
            updatePanelClearance()
            root.popupOpened()
        }
        onClosed: {
            if (root.idlePage) root.idlePage.releasePanelClearance()
            root.popupClosed()
        }
        // The content can grow after opening (Steam's placement prompt, a page turn).
        onHeightChanged: updatePanelClearance()
        onYChanged: updatePanelClearance()
        function updatePanelClearance(): void {
            if (!root.idlePage || !visible)
                return
            let rootTopInPage = root.mapToItem(root.idlePage, 0, 0).y
            root.idlePage.requestPanelClearance(rootTopInPage + presetPopup.y, presetPopup.height)
        }

        width: {
            var win = root.appWindow
            var w = Theme.scaled(600) + 2 * padding
            return win ? Math.min(w, win.width) : w
        }

        y: {
            var _v = visible // Force re-evaluation when popup opens (mapToItem is not reactive)
            var win = root.appWindow
            if (win) {
                let globalY = root.mapToItem(null, 0, 0).y
                let spaceBelow = win.height - globalY - root.height - Theme.spacingSmall
                let spaceAbove = globalY - Theme.spacingSmall
                if (height > spaceBelow && spaceAbove > spaceBelow)
                    return -height - Theme.spacingSmall
            }
            return parent.height + Theme.spacingSmall
        }

        x: {
            var _v = visible // Force re-evaluation when popup opens (mapToItem is not reactive)
            var win = root.appWindow
            if (win) {
                let globalX = root.mapToItem(null, 0, 0).x
                let centered = -width / 2 + parent.width / 2
                if (globalX + centered + width > win.width)
                    centered = win.width - globalX - width
                if (globalX + centered < 0)
                    centered = -globalX
                return centered
            }
            return -width / 2 + parent.width / 2
        }

        background: Rectangle {
            // With the glass chrome on, float the pills directly (matching the centre
            // inline preset rows); otherwise show the opaque surface panel.
            readonly property bool hasGlassChrome: Theme.glassChrome
            color: hasGlassChrome ? "transparent" : Theme.surfaceColor
            radius: Theme.cardRadius
            border.color: Theme.borderColor
            border.width: hasGlassChrome ? 0 : 1
        }
    }
}
