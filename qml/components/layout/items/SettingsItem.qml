// `layer.effect` declares an inline component, so this file's ids are not statically
// resolvable inside it without this pragma. No delegates here, so no `required property`.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Effects
import Decenza

LayoutWidgetItem {
    id: root

    // Compact only: in a centre zone this type is compiled to CustomItem
    // (LayoutItemDelegate.isCompiled).
    implicitWidth: compactContent.implicitWidth
    implicitHeight: compactContent.implicitHeight

    function goToSettings() {
            AppShell.settingsRequested("")
    }

    // --- COMPACT MODE ---
    Item {
        id: compactContent
        anchors.fill: parent
        implicitWidth: Theme.bottomBarHeight
        implicitHeight: Theme.bottomBarHeight

        Image {
            anchors.centerIn: parent
            source: "qrc:/icons/settings.svg"
            sourceSize.width: Theme.scaled(32)
            sourceSize.height: Theme.scaled(32)
            Accessible.ignored: true

            layer.enabled: true
            layer.smooth: true
            layer.effect: MultiEffect {
                colorization: 1.0
                colorizationColor: root.zoneTextColor
            }
        }

        AccessibleTapHandler {
            anchors.fill: parent
            accessibleName: TranslationManager.translate("layout.settings.accessible.open", "Settings. Open application settings")
            accessibleDescription: LayoutActions.gestureHint(root.modelData)
            supportDoubleClick: LayoutActions.hasGesture(root.modelData, "doubleclickAction")
            onAccessibleClicked: root.goToSettings()
            // Gated, not `true`: this widget reserves no destination
            // (gestureReservedDestination(), layoutcatalog.cpp), so the tap is the ONLY route
            // to its page, and a started long-press timer swallows that tap even when unset.
            supportLongPress: !!(root.modelData && root.modelData.longPressAction)
            onAccessibleLongPressed: LayoutActions.runGesture(root.modelData, "longPressAction", null)
            onAccessibleDoubleClicked: LayoutActions.runGesture(root.modelData, "doubleclickAction", null)
        }
    }

}
