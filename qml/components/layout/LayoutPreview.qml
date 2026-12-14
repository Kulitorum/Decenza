import QtQuick
import QtQuick.Layouts
import Decenza

// Mirrors StatusBar.qml + IdlePage.qml (zone components, margins, offsets, colors, the
// lower-mid-bar height gate) at the 960x600 reference size, then scales to fit.
Item {
    id: previewRoot
    clip: true

    // Default to the saved setting; BackgroundPickerDialog binds the highlighted,
    // unsaved candidate instead.
    property url backgroundImageSource: Settings.theme.backgroundImageUrl
    property string backgroundPresetSource: Settings.theme.backgroundPreset
    property string backgroundPatternSource: Settings.theme.backgroundPattern
    // A bool, not an id: the choice only affects the render, and the preview draws the
    // already-rendered image.
    property bool backgroundShotSource: Settings.theme.backgroundSource === "shot"

    // Theme still describes the CURRENT background while the chooser previews an unapplied
    // one, so derive the mockup's colours from the candidate.
    readonly property var _derived: backgroundPresetSource.length > 0
        ? Settings.theme.deriveColorsFor(backgroundPresetSource)
        : ({})
    readonly property bool _derives: _derived.text !== undefined
    readonly property color _previewText: _derives ? _derived.text : Theme.textColor
    readonly property color _previewSurface: _derives ? _derived.surface : Theme.surfaceColor
    readonly property color _previewBottomBar: _derives ? _derived.surface : Theme.bottomBarColor
    // Chips and tiles, so their fill follows the candidate along with their text.
    readonly property color _previewFill: _derives ? _derived.actionTile : "transparent"

    readonly property var _cfg: LayoutService.layoutConfiguration
    function _items(z) { var d = _cfg; return LayoutService.getZoneItems(z) }
    function _scale(z) { var d = _cfg; return LayoutService.getZoneScale(z) }
    function _offset(z) { var d = _cfg; return LayoutService.getZoneYOffset(z) }
    function _opt(z, k, dv) { var d = _cfg; return LayoutService.getZoneOption(z, k, dv) }

    Item {
        id: canvas
        width: Theme.scaled(960)
        height: Theme.scaled(600)
        anchors.centerIn: parent
        scale: Math.min(parent.width / Math.max(1, width),
                        parent.height / Math.max(1, height))
        transformOrigin: Item.Center

        BackgroundSurface {
            anchors.fill: parent
            presetId: previewRoot.backgroundPresetSource
            patternId: previewRoot.backgroundPatternSource
            shotChart: previewRoot.backgroundShotSource
            imageSource: previewRoot.backgroundImageSource
        }

        // ---- Status bar (StatusBar.qml) ----
        Rectangle {
            id: previewStatusBar
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            height: Theme.statusBarHeight
            property string _style: previewRoot._opt("statusBar", "style", "standard")
            property color _opaqueColor: _style !== "standard" ? Theme.zoneBackgroundColor(_style)
                                                              : previewRoot._previewSurface
            // StatusBar.qml's scrim.
            color: Theme.glassChrome ? Theme.chromeFill(_opaqueColor) : _opaqueColor

            LayoutBarZone {

                contentColorOverride: previewRoot._derives ? previewRoot._previewText : "transparent"
                fillColorOverride: previewRoot._derives ? previewRoot._previewFill : "transparent"
                anchors.fill: parent
                anchors.leftMargin: Theme.chartMarginSmall
                anchors.rightMargin: Theme.spacingLarge
                zoneName: "statusBar"
                items: previewRoot._items("statusBar")
                distribution: previewRoot._opt("statusBar", "distribution", "packed")
                alignment: previewRoot._opt("statusBar", "alignment", "center")
                zoneStyle: previewStatusBar._style
            }
        }

        // ---- Page area below the status bar (IdlePage coordinate space) ----
        Item {
            id: pageArea
            anchors.top: previewStatusBar.bottom
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.right: parent.right

            // Top info section (topLeft / topRight)
            ColumnLayout {
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.margins: Theme.standardMargin
                anchors.topMargin: Theme.pageTopMargin
                spacing: Theme.scaled(20)

                RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    spacing: Theme.scaled(50)

                    LayoutBarZone {

                        contentColorOverride: previewRoot._derives ? previewRoot._previewText : "transparent"
                        fillColorOverride: previewRoot._derives ? previewRoot._previewFill : "transparent"
                        zoneName: "topLeft"
                        items: previewRoot._items("topLeft")
                        distribution: previewRoot._opt("topLeft", "distribution", "packed")
                        alignment: previewRoot._opt("topLeft", "alignment", "center")
                        zoneStyle: previewRoot._opt("topLeft", "style", "standard")
                        itemSize: previewRoot._opt("topLeft", "itemSize", "compact")
                    }
                    Item { Layout.fillWidth: true }
                    LayoutBarZone {
                        contentColorOverride: previewRoot._derives ? previewRoot._previewText : "transparent"
                        fillColorOverride: previewRoot._derives ? previewRoot._previewFill : "transparent"
                        zoneName: "topRight"
                        items: previewRoot._items("topRight")
                        distribution: previewRoot._opt("topRight", "distribution", "packed")
                        alignment: previewRoot._opt("topRight", "alignment", "center")
                        zoneStyle: previewRoot._opt("topRight", "style", "standard")
                        itemSize: previewRoot._opt("topRight", "itemSize", "compact")
                    }
                }
            }

            // Center content (centerStatus / centerTop / centerMiddle)
            ColumnLayout {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.verticalCenterOffset: Theme.scaled(50)
                anchors.leftMargin: Theme.standardMargin
                anchors.rightMargin: Theme.standardMargin
                spacing: Theme.scaled(20)

                LayoutCenterZone {

                    contentColorOverride: previewRoot._derives ? previewRoot._previewText : "transparent"
                    fillColorOverride: previewRoot._derives ? previewRoot._previewFill : "transparent"
                    Layout.fillWidth: true
                    Layout.topMargin: previewRoot._offset("centerStatus")
                    zoneName: "centerStatus"
                    items: previewRoot._items("centerStatus")
                    zoneScale: previewRoot._scale("centerStatus")
                    alignment: previewRoot._opt("centerStatus", "alignment", "center")
                    zoneStyle: previewRoot._opt("centerStatus", "style", "standard")
                    visible: previewRoot._items("centerStatus").length > 0
                }
                LayoutCenterZone {
                    contentColorOverride: previewRoot._derives ? previewRoot._previewText : "transparent"
                    fillColorOverride: previewRoot._derives ? previewRoot._previewFill : "transparent"
                    Layout.fillWidth: true
                    Layout.topMargin: previewRoot._offset("centerTop")
                    zoneName: "centerTop"
                    items: previewRoot._items("centerTop")
                    zoneScale: previewRoot._scale("centerTop")
                    alignment: previewRoot._opt("centerTop", "alignment", "center")
                    zoneStyle: previewRoot._opt("centerTop", "style", "standard")
                }
                LayoutCenterZone {
                    contentColorOverride: previewRoot._derives ? previewRoot._previewText : "transparent"
                    fillColorOverride: previewRoot._derives ? previewRoot._previewFill : "transparent"
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: previewRoot._offset("centerMiddle")
                    zoneName: "centerMiddle"
                    items: previewRoot._items("centerMiddle")
                    zoneScale: previewRoot._scale("centerMiddle")
                    alignment: previewRoot._opt("centerMiddle", "alignment", "center")
                    zoneStyle: previewRoot._opt("centerMiddle", "style", "standard")
                    visible: previewRoot._items("centerMiddle").length > 0
                }
            }

            // Lower-mid bar: height-gated, grows to fit large item-size, as in IdlePage.
            property real lowerMidFullHeight: Math.max(Theme.scaled(82), lmbPreviewZone.implicitHeight)
            property bool lowerMidVisible: previewRoot._items("lowerMidBar").length > 0
                && (height - Theme.bottomBarHeight - lowerMidFullHeight) >= Theme.scaled(220)

            Rectangle {
                id: previewLowerMid
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: previewBottomBar.top
                anchors.bottomMargin: -previewRoot._offset("lowerMidBar")
                visible: pageArea.lowerMidVisible
                height: visible ? pageArea.lowerMidFullHeight : 0
                color: Theme.zoneBackgroundColor(previewRoot._opt("lowerMidBar", "style", "standard"))

                LayoutBarZone {

                    contentColorOverride: previewRoot._derives ? previewRoot._previewText : "transparent"
                    fillColorOverride: previewRoot._derives ? previewRoot._previewFill : "transparent"
                    id: lmbPreviewZone
                    anchors.fill: parent
                    anchors.leftMargin: Theme.spacingMedium
                    anchors.rightMargin: Theme.spacingMedium
                    zoneName: "lowerMidBar"
                    items: previewRoot._items("lowerMidBar")
                    distribution: previewRoot._opt("lowerMidBar", "distribution", "packed")
                    alignment: previewRoot._opt("lowerMidBar", "alignment", "center")
                    zoneStyle: previewRoot._opt("lowerMidBar", "style", "standard")
                    itemSize: previewRoot._opt("lowerMidBar", "itemSize", "compact")
                    zoneScale: previewRoot._scale("lowerMidBar")
                }
            }

            // Bottom bar (bottomLeft / bottomRight)
            Rectangle {
                id: previewBottomBar
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: Math.max(Theme.bottomBarHeight, blPreviewZone.implicitHeight, brPreviewZone.implicitHeight)
                // IdlePage's bottom bar.
                color: Theme.glassChrome ? Theme.chromeFill(previewRoot._previewSurface)
                                         : previewRoot._previewBottomBar
                // opacity < 1 forces the scrim through the alpha pass (see
                // docs/CLAUDE_MD/QML_GOTCHAS.md "Translucent element renders opaque").
                opacity: Theme.glassChrome ? 0.99 : 1.0

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: Theme.spacingMedium
                    anchors.rightMargin: Theme.spacingMedium
                    spacing: Theme.spacingMedium

                    LayoutBarZone {

                        contentColorOverride: previewRoot._derives ? previewRoot._previewText : "transparent"
                        fillColorOverride: previewRoot._derives ? previewRoot._previewFill : "transparent"
                        id: blPreviewZone
                        zoneName: "bottomLeft"
                        items: previewRoot._items("bottomLeft")
                        Layout.fillHeight: true
                        distribution: previewRoot._opt("bottomLeft", "distribution", "packed")
                        alignment: previewRoot._opt("bottomLeft", "alignment", "center")
                        zoneStyle: previewRoot._opt("bottomLeft", "style", "standard")
                        itemSize: previewRoot._opt("bottomLeft", "itemSize", "compact")
                    }
                    Item { Layout.fillWidth: true }
                    LayoutBarZone {
                        contentColorOverride: previewRoot._derives ? previewRoot._previewText : "transparent"
                        fillColorOverride: previewRoot._derives ? previewRoot._previewFill : "transparent"
                        id: brPreviewZone
                        zoneName: "bottomRight"
                        items: previewRoot._items("bottomRight")
                        Layout.fillHeight: true
                        distribution: previewRoot._opt("bottomRight", "distribution", "packed")
                        alignment: previewRoot._opt("bottomRight", "alignment", "center")
                        zoneStyle: previewRoot._opt("bottomRight", "style", "standard")
                        itemSize: previewRoot._opt("bottomRight", "itemSize", "compact")
                    }
                }
            }
        }
    }
}
