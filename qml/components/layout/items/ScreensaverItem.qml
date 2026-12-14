// Bound: the Loader components below read this file's ids. No Repeater or delegate here, and
// modelData is a declared property (LayoutWidgetItem.qml:13), not an injected role.
pragma ComponentBehavior: Bound
import QtQuick
import Decenza

LayoutWidgetItem {
    id: root

    readonly property string screensaverSubtype: {
        var type = modelData.type || ""
        if (type === "screensaverFlipClock") return "flipclock"
        if (type === "screensaverPipes") return "pipes"
        if (type === "screensaverAttractor") return "attractor"
        if (type === "screensaverShotMap") return "shotmap"
        return ""
    }

    readonly property bool requiresQuick3D:
        screensaverSubtype === "pipes"

    readonly property bool canRender: !requiresQuick3D || Settings.app.hasQuick3D

    readonly property string displayLabel: {
        switch (screensaverSubtype) {
            case "flipclock": return TranslationManager.translate("layoutEditor.widgetFlipClock", "Flip Clock")
            case "pipes":     return TranslationManager.translate("layoutEditor.widget3DPipes", "3D Pipes")
            case "attractor": return TranslationManager.translate("layoutEditor.widgetAttractors", "Attractors")
            case "shotmap":   return TranslationManager.translate("layoutEditor.widgetShotMap", "Shot Map")
            default:          return TranslationManager.translate("layoutEditor.catScreensavers", "Screensavers")
        }
    }

    readonly property string displayIcon: {
        switch (screensaverSubtype) {
            case "flipclock": return "qrc:/icons/sleep.svg"
            case "pipes":     return "qrc:/icons/sparkle.svg"
            case "attractor": return "qrc:/icons/sparkle.svg"
            case "shotmap":   return "qrc:/icons/wifi.svg"
            default:          return "qrc:/icons/sleep.svg"
        }
    }

    // 0.0 = small (fit width), 1.0 = large (fit height)
    readonly property real clockScale: typeof modelData.clockScale === "number" ? modelData.clockScale : 1.0
    // 1.0 = standard, 1.7 = wide
    readonly property real mapScale: typeof modelData.mapScale === "number" ? modelData.mapScale : 1.0
    // "" = use global, "dark", "bright", "satellite"
    readonly property string mapTexture: typeof modelData.mapTexture === "string" ? modelData.mapTexture : ""
    readonly property bool isFlipClock: screensaverSubtype === "flipclock"
    property string pendingScreensaverTypeRequest: ""

    implicitWidth: isCompact ? compactContent.implicitWidth : fullContent.implicitWidth
    implicitHeight: isCompact ? compactContent.implicitHeight : fullContent.implicitHeight

    function activateScreensaver() {
        if (pendingScreensaverTypeRequest.length > 0)
            return
        pendingScreensaverTypeRequest = ScreensaverService.setScreensaverType(root.screensaverSubtype)
        HomePresetActions.sleepMachine()
    }

    Connections {
        target: ScreensaverService
        function onCompleted(requestId, operation, success, result, reason) {
            if (operation !== "set-type" || requestId !== root.pendingScreensaverTypeRequest)
                return
            root.pendingScreensaverTypeRequest = ""
        }
    }

    // --- COMPACT MODE (bar zones) ---
    Item {
        id: compactContent
        visible: root.isCompact
        anchors.fill: parent
        implicitWidth: compactPreview.implicitWidth
        implicitHeight: Theme.bottomBarHeight

        Item {
            id: compactPreview
            anchors.fill: parent
            anchors.topMargin: Theme.spacingSmall
            anchors.bottomMargin: Theme.spacingSmall
            clip: true
            implicitWidth: {
                var h = Theme.bottomBarHeight - Theme.spacingSmall * 2
                if (root.isFlipClock) return h * 2.5
                if (root.screensaverSubtype === "shotmap") return h * 1.5 * root.mapScale
                return h * 1.5
            }

            // A Loader destroys the text nodes when hidden, preventing stale
            // QSGDefaultGlyphNode updates on the render thread.
            Loader {
                id: compactFlipLoader
                anchors.centerIn: parent
                width: parent.width / 0.756
                height: parent.width / 1.764
                active: root.isFlipClock && root.isCompact
                visible: root.isFlipClock
                sourceComponent: FlipClockScreensaver {
                    running: compactFlipLoader.visible && compactContent.visible
                    backgroundColor: "transparent"
                }
            }

            StrangeAttractorScreensaver {
                anchors.fill: parent
                visible: root.screensaverSubtype === "attractor"
                running: visible && compactContent.visible
            }

            // Active only when compact, to avoid a duplicate View3D
            Loader {
                id: compactPipesLoader
                anchors.fill: parent
                active: Settings.app.hasQuick3D && root.screensaverSubtype === "pipes" && root.isCompact
                visible: root.screensaverSubtype === "pipes"
                // By URL: PipesScreensaver is only in the module when Quick3D is.
                source: Qt.resolvedUrl("../../PipesScreensaver.qml")
                Binding {
                    target: compactPipesLoader.item
                    property: "running"
                    value: compactPipesLoader.visible && compactContent.visible
                }
            }

            // Active only when compact, to avoid duplicate instances
            Loader {
                id: compactShotMapLoader
                anchors.fill: parent
                active: root.screensaverSubtype === "shotmap" && root.isCompact
                visible: root.screensaverSubtype === "shotmap"
                sourceComponent: ShotMapScreensaver {
                    running: compactShotMapLoader.visible && compactContent.visible
                    widgetMode: true
                    mapTexture: root.mapTexture !== "" ? root.mapTexture : ScreensaverService.state.shotMapTexture
                }
            }

            // Fallback without Quick3D
            Rectangle {
                anchors.fill: parent
                color: "#333333"
                radius: Theme.cardRadius
                visible: !root.canRender

                Text {
                    anchors.centerIn: parent
                    text: root.displayLabel
                    color: Theme.textSecondaryColor
                    font: Theme.captionFont
                }
            }
        }

        AccessibleTapHandler {
            anchors.fill: parent
            accessibleName: TranslationManager.translate("layout.accessible.activateScreensaver", "Activate %1 screensaver").arg(root.displayLabel)
            onAccessibleClicked: root.activateScreensaver()
        }
    }

    // --- FULL MODE (center zones) ---
    Item {
        id: fullContent
        visible: !root.isCompact
        anchors.fill: parent
        implicitWidth: Theme.scaled(200)
        implicitHeight: Theme.scaled(120)

        Rectangle {
            anchors.fill: parent
            color: "#000000"
            radius: Theme.cardRadius
            visible: !root.isFlipClock
        }

        // Live preview
        Item {
            anchors.fill: parent
            anchors.margins: root.isFlipClock ? 0 : 1
            clip: true

            // Loader for the same reason as the compact flip clock
            Loader {
                id: fullFlipLoader
                anchors.centerIn: parent
                // Virtual size so the clock's cardWidth (parent.width / 5.04) wins its min()
                width: parent.width / 0.756
                height: parent.width / 1.764
                active: root.isFlipClock && !root.isCompact
                visible: root.isFlipClock
                sourceComponent: FlipClockScreensaver {
                    running: fullFlipLoader.visible && fullContent.visible
                    backgroundColor: "transparent"
                }
            }

            StrangeAttractorScreensaver {
                anchors.fill: parent
                visible: root.screensaverSubtype === "attractor"
                running: visible && fullContent.visible
            }

            // By URL: PipesScreensaver is only in the module when Quick3D is
            Loader {
                id: fullPipesLoader
                anchors.fill: parent
                active: Settings.app.hasQuick3D && root.screensaverSubtype === "pipes" && !root.isCompact
                visible: root.screensaverSubtype === "pipes"
                source: Qt.resolvedUrl("../../PipesScreensaver.qml")
                Binding {
                    target: fullPipesLoader.item
                    property: "running"
                    value: fullPipesLoader.visible && fullContent.visible
                }
            }

            Loader {
                id: fullShotMapLoader
                anchors.fill: parent
                active: root.screensaverSubtype === "shotmap" && !root.isCompact
                visible: root.screensaverSubtype === "shotmap"
                sourceComponent: ShotMapScreensaver {
                    running: fullShotMapLoader.visible && fullContent.visible
                    widgetMode: true
                    mapTexture: root.mapTexture !== "" ? root.mapTexture : ScreensaverService.state.shotMapTexture
                }
            }

            // Fallback without Quick3D
            Text {
                anchors.centerIn: parent
                visible: !root.canRender
                text: root.displayLabel + "\n(requires 3D)"
                color: Theme.textSecondaryColor
                horizontalAlignment: Text.AlignHCenter
                font: Theme.captionFont
            }
        }

        AccessibleTapHandler {
            anchors.fill: parent
            accessibleName: TranslationManager.translate("layout.accessible.activateScreensaver", "Activate %1 screensaver").arg(root.displayLabel)
            onAccessibleClicked: root.activateScreensaver()
        }
    }
}
