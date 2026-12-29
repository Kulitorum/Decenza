// Bound lets the `sourceComponent` previews resolve `card` statically. The status-bar
// Repeater's delegate needs no `required property`: its LayoutItemDelegate base
// already declares `modelData` required.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import Decenza

Rectangle {
    id: card

    property var entryData: ({})
    property int displayMode: 0  // 0=full preview, 1=compact list
    property bool isSelected: false
    property bool showBadge: true
    property bool livePreview: false  // Always render live, for thumbnail capture

    width: parent ? parent.width : 100
    visible: !(displayMode === 1 && entryType !== "item" && entryType !== "theme")

    height: {
        if (displayMode === 1) {
            return Theme.bottomBarHeight
        }
        if (entryType === "item") {
            return Theme.scaled(120)
        }
        if (entryType === "zone") {
            if (isBarZone) {
                return Theme.bottomBarHeight + Theme.scaled(8)
            }
            let refW = Theme.scaled(800)
            let availW = (width > 0 ? width : 100) - Theme.scaled(8)
            let s = Math.min(1.0, availW / refW)
            return Theme.scaled(120) * s + Theme.scaled(8)
        }
        if (entryType === "layout") {
            return Theme.scaled(160)
        }
        if (entryType === "theme") {
            // Matches the 300x200 thumbnail
            let tw = (width > 0 ? width : 100) - Theme.scaled(8)
            return tw * 2 / 3 + Theme.scaled(8)
        }
        return Theme.scaled(44)
    }
    radius: Theme.cardRadius
    color: isSelected ? Qt.rgba(Theme.primaryColor.r, Theme.primaryColor.g, Theme.primaryColor.b, 0.15)
                      : Theme.backgroundColor
    border.color: isSelected ? Theme.primaryColor : Theme.borderColor
    border.width: isSelected ? 2 : 1

    // Thumbnail URLs the host projects onto the entry (saved with it)
    readonly property string thumbnailFullUrl: entryData.thumbnailFullUrl || ""
    readonly property string thumbnailCompactUrl: entryData.thumbnailCompactUrl || ""
    readonly property string entryThumbnailUrl: displayMode === 0 ? thumbnailFullUrl : thumbnailCompactUrl

    // Same thumbnail looked up by id, for entries the projection did not annotate
    readonly property string localThumbnailSource: {
        void(LibraryService.revision)
        if (livePreview) return ""
        var id = entryData.id || ""
        if (id === "") return ""
        return LibraryService.thumbnailUrl(id, displayMode === 1)
    }

    readonly property string thumbnailUrl: entryThumbnailUrl !== "" ? entryThumbnailUrl : localThumbnailSource
    readonly property bool hasThumbnail: thumbnailUrl !== ""
    readonly property bool thumbnailFailed: displayMode === 0 ? fullThumbnail.status === Image.Error
        : entryType === "item" ? compactItemThumbnail.status === Image.Error
        : compactThemeThumbnail.status === Image.Error
    readonly property bool hasPreviewData: Object.keys(entryData.data || {}).length > 0
    readonly property bool useLivePreview: livePreview || ((!hasThumbnail || thumbnailFailed) && hasPreviewData)
    readonly property bool previewMissing: !livePreview && (!hasThumbnail || thumbnailFailed)
        && (entryType === "theme" || !hasPreviewData)

    readonly property string entryType: entryData.type || ""
    readonly property var entryItemData: {
        var d = entryData.data || {}
        return d.item || {}
    }
    readonly property var entryZoneItems: {
        var d = entryData.data || {}
        return d.items || []
    }
    readonly property string itemContent: entryItemData.content || ""

    readonly property string entryZoneName: {
        var d = entryData.data || {}
        return d.zoneName || ""
    }
    readonly property string entryThemeName: {
        var d = entryData.data || {}
        var t = d.theme || {}
        return t.name || ""
    }

    readonly property bool isBarZone: entryZoneName.startsWith("top") ||
                                       entryZoneName.startsWith("bottom") ||
                                       entryZoneName === "statusBar"

    readonly property var layoutZones: {
        var d = entryData.data || {}
        var layout = d.layout || {}
        return layout.zones || {}
    }
    readonly property var layoutStatusBarItems: layoutZones.statusBar || []
    readonly property var layoutTopLeftItems: layoutZones.topLeft || []
    readonly property var layoutTopRightItems: layoutZones.topRight || []
    readonly property var layoutCenterStatusItems: layoutZones.centerStatus || []
    readonly property var layoutCenterTopItems: layoutZones.centerTop || []
    readonly property var layoutCenterMiddleItems: layoutZones.centerMiddle || []
    readonly property var layoutBottomLeftItems: layoutZones.bottomLeft || []
    readonly property var layoutBottomRightItems: layoutZones.bottomRight || []

    // Action tiles are compiled before CustomItem can render them
    readonly property var previewModelData: {
        var src = entryItemData
        var d = {}
        for (let key in src) d[key] = src[key]
        d.id = d.id || "preview"
        var compiled = LayoutActions.compiledTile(d.type || "", d, Theme.actionTileColor)
        if (compiled) {
            for (let key2 in compiled) d[key2] = compiled[key2]
        } else if (d.type && d.type !== "custom" && !d.content && !d.image) {
            // Show the catalog label without starting live readouts for each thumbnail.
            d.content = card.getItemDisplayName(d.type)
        }
        return d
    }

    function typeBadgeColor(type) {
        switch (type) {
            case "item": return Theme.primaryColor
            case "zone": return Theme.accentColor
            case "layout": return Theme.successColor
            case "theme": return Theme.warningColor
            default: return Theme.textSecondaryColor
        }
    }

    function typeBadgeLabel(type) {
        switch (type) {
            case "item": return "ITEM"
            case "zone": return "ZONE"
            case "layout": return "LAYOUT"
            default: return type.toUpperCase()
        }
    }

    // --- FULL PREVIEW MODE ---
    Item {
        id: fullLayout
        visible: card.displayMode === 0
        anchors.fill: parent
        anchors.margins: Theme.scaled(4)
        implicitHeight: Theme.scaled(36)

        Rectangle {
            id: typeBadge
            visible: card.showBadge
            z: 1
            anchors.top: parent.top
            anchors.left: parent.left
            width: badgeText.implicitWidth + Theme.scaled(6)
            height: Theme.scaled(14)
            radius: Theme.scaled(3)
            color: card.typeBadgeColor(card.entryType)
            opacity: 0.8

            Text {
                id: badgeText
                anchors.centerIn: parent
                text: card.typeBadgeLabel(card.entryType)
                color: Theme.textOnFill(card.typeBadgeColor(card.entryType))
                font.family: Theme.captionFont.family
                font.pixelSize: Theme.scaled(8)
                font.bold: true
            }
        }

        Image {
            id: fullThumbnail
            visible: card.hasThumbnail
            anchors.fill: parent
            source: card.displayMode === 0 && !card.livePreview ? card.thumbnailUrl : ""
            fillMode: Image.PreserveAspectFit
            asynchronous: true
            sourceSize.width: width * Screen.devicePixelRatio
            sourceSize.height: height * Screen.devicePixelRatio
        }

        Tr {
            anchors.centerIn: parent
            width: parent.width - Theme.spacingMedium * 2
            visible: card.previewMissing
            key: "library.previewUnavailable"
            fallback: "Preview unavailable"
            color: Theme.textSecondaryColor
            font: Theme.captionFont
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
        }

        // Theme name overlay
        Rectangle {
            visible: card.entryType === "theme" && card.entryThemeName !== ""
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: themeNameText.implicitHeight + Theme.scaled(6)
            color: Theme.imageCaptionBackgroundColor
            z: 1

            Text {
                id: themeNameText
                anchors.centerIn: parent
                width: parent.width - Theme.scaled(8)
                text: card.entryThemeName
                color: Theme.contrastColorFor("black")
                font.family: Theme.captionFont.family
                font.pixelSize: Theme.scaled(10)
                font.bold: true
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
            }
        }

        // Item preview
        Loader {
            active: card.displayMode === 0 && card.entryType === "item" && card.useLivePreview
            anchors.fill: parent
            sourceComponent: Component {
                CustomItem {
                    isCompact: false
                    modelData: card.previewModelData
                }
            }
        }

        // Zone preview
        Loader {
            active: card.displayMode === 0 && card.entryType === "zone" && card.useLivePreview
            anchors.fill: parent
            sourceComponent: Component {
                Item {
                    clip: true
                    LayoutCenterZone {
                        visible: !card.isBarZone
                        width: Theme.scaled(800)
                        anchors.centerIn: parent
                        zoneName: card.entryZoneName || "centerTop"
                        items: card.entryZoneItems
                        scale: Math.min(parent.width / Math.max(1, width), 1.0)
                        transformOrigin: Item.Center
                    }
                    LayoutBarZone {
                        visible: card.isBarZone
                        anchors.centerIn: parent
                        zoneName: card.entryZoneName
                        items: card.entryZoneItems
                        scale: Math.min(parent.width / Math.max(1, implicitWidth), 1.0)
                        transformOrigin: Item.Center
                    }
                }
            }
        }

        // Layout preview
        Loader {
            active: card.displayMode === 0 && card.entryType === "layout" && card.useLivePreview
            anchors.fill: parent
            sourceComponent: Component {
                Item {
                    clip: true
                    Item {
                        width: Theme.scaled(800)
                        height: Theme.scaled(480)
                        anchors.centerIn: parent
                        scale: Math.min(parent.width / Math.max(1, width),
                                       parent.height / Math.max(1, height))
                        transformOrigin: Item.Center

                        Rectangle {
                            anchors.fill: parent
                            color: Theme.backgroundColor
                        }

                        Rectangle {
                            anchors.top: parent.top
                            anchors.left: parent.left
                            anchors.right: parent.right
                            height: Theme.statusBarHeight
                            color: Theme.surfaceColor
                            visible: card.layoutStatusBarItems.length > 0

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: Theme.scaled(4)
                                anchors.rightMargin: Theme.scaled(4)
                                spacing: Theme.spacingMedium

                                Repeater {
                                    model: card.layoutStatusBarItems
                                    delegate: LayoutItemDelegate {
                                        zoneName: "statusBar"
                                        Layout.fillWidth: modelData.type === "spacer"
                                    }
                                }
                            }
                        }

                        RowLayout {
                            anchors.top: parent.top
                            anchors.topMargin: (card.layoutStatusBarItems.length > 0
                                ? Theme.statusBarHeight : 0) + Theme.scaled(8)
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.leftMargin: Theme.scaled(8)
                            anchors.rightMargin: Theme.scaled(8)
                            spacing: Theme.scaled(20)

                            LayoutBarZone {
                                zoneName: "topLeft"
                                items: card.layoutTopLeftItems
                            }
                            Item { Layout.fillWidth: true }
                            LayoutBarZone {
                                zoneName: "topRight"
                                items: card.layoutTopRightItems
                            }
                        }

                        ColumnLayout {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.verticalCenterOffset: Theme.scaled(20)
                            anchors.leftMargin: Theme.scaled(8)
                            anchors.rightMargin: Theme.scaled(8)
                            spacing: Theme.scaled(10)

                            LayoutCenterZone {
                                Layout.fillWidth: true
                                zoneName: "centerStatus"
                                items: card.layoutCenterStatusItems
                                visible: card.layoutCenterStatusItems.length > 0
                            }
                            LayoutCenterZone {
                                Layout.fillWidth: true
                                zoneName: "centerTop"
                                items: card.layoutCenterTopItems
                            }
                            LayoutCenterZone {
                                Layout.fillWidth: true
                                zoneName: "centerMiddle"
                                items: card.layoutCenterMiddleItems
                                visible: card.layoutCenterMiddleItems.length > 0
                            }
                        }

                        Rectangle {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            height: Theme.bottomBarHeight
                            color: Theme.surfaceColor

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: Theme.spacingMedium
                                anchors.rightMargin: Theme.spacingMedium
                                spacing: Theme.spacingMedium

                                LayoutBarZone {
                                    zoneName: "bottomLeft"
                                    items: card.layoutBottomLeftItems
                                    Layout.fillHeight: true
                                }
                                Item { Layout.fillWidth: true }
                                LayoutBarZone {
                                    zoneName: "bottomRight"
                                    items: card.layoutBottomRightItems
                                    Layout.fillHeight: true
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // --- COMPACT LIST MODE (items) - matches CustomItem compact rendering ---
    Item {
        visible: card.displayMode === 1 && card.entryType === "item"
        anchors.fill: parent

        // Type badge
        Rectangle {
            visible: card.showBadge
            z: 1
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.leftMargin: Theme.scaled(4)
            anchors.topMargin: Theme.scaled(4)
            width: compactItemBadgeText.implicitWidth + Theme.scaled(6)
            height: Theme.scaled(14)
            radius: Theme.scaled(3)
            color: card.typeBadgeColor(card.entryType)
            opacity: 0.8

            Text {
                id: compactItemBadgeText
                anchors.centerIn: parent
                text: card.typeBadgeLabel(card.entryType)
                color: Theme.textOnFill(card.typeBadgeColor(card.entryType))
                font.family: Theme.captionFont.family
                font.pixelSize: Theme.scaled(8)
                font.bold: true
            }
        }

        Image {
            id: compactItemThumbnail
            visible: card.hasThumbnail
            anchors.fill: parent
            anchors.margins: Theme.spacingSmall
            source: card.displayMode === 1 && card.entryType === "item" && !card.livePreview ? card.thumbnailUrl : ""
            fillMode: Image.PreserveAspectFit
            asynchronous: true
            sourceSize.width: width * Screen.devicePixelRatio
            sourceSize.height: height * Screen.devicePixelRatio
        }

        // Item preview
        Loader {
            active: card.displayMode === 1 && card.entryType === "item" && card.useLivePreview
            anchors.fill: parent
            sourceComponent: Component {
                CustomItem {
                    isCompact: true
                    modelData: card.previewModelData
                }
            }
        }
    }

    // --- COMPACT LIST MODE (zones, layouts, thumbnails) ---
    RowLayout {
        visible: card.displayMode === 1 && card.entryType !== "item"
        anchors.fill: parent
        anchors.leftMargin: Theme.scaled(6)
        anchors.rightMargin: Theme.scaled(6)
        spacing: Theme.scaled(4)

        // Type badge
        Rectangle {
            visible: card.showBadge
            Layout.preferredWidth: compactBadgeText.implicitWidth + Theme.scaled(6)
            Layout.preferredHeight: Theme.scaled(14)
            radius: Theme.scaled(3)
            color: card.typeBadgeColor(card.entryType)
            opacity: 0.8

            Text {
                id: compactBadgeText
                anchors.centerIn: parent
                text: card.typeBadgeLabel(card.entryType)
                color: Theme.textOnFill(card.typeBadgeColor(card.entryType))
                font.family: Theme.captionFont.family
                font.pixelSize: Theme.scaled(8)
                font.bold: true
            }
        }

        Image {
            id: compactThemeThumbnail
            visible: card.entryType === "theme" && card.hasThumbnail
            Layout.preferredWidth: Theme.scaled(40)
            Layout.preferredHeight: Theme.scaled(27)
            source: card.displayMode === 1 && card.entryType === "theme" && !card.livePreview ? card.thumbnailUrl : ""
            fillMode: Image.PreserveAspectFit
            asynchronous: true
        }

        // Content preview
        Text {
            Layout.fillWidth: true
            text: {
                if (card.entryType === "theme")
                    return card.entryThemeName || TranslationManager.translate("library.entry.theme", "Theme")
                if (card.entryType === "zone")
                    return TranslationManager.translate("library.entry.zoneItems", "%1 items").arg(card.entryZoneItems.length)
                return TranslationManager.translate("library.entry.layout", "Layout")
            }
            color: Theme.textColor
            font: Theme.captionFont
            elide: Text.ElideRight
        }
    }

    Accessible.role: Accessible.Button
    Accessible.name: {
        if (entryType === "theme")
            return entryThemeName || TranslationManager.translate("library.entry.theme", "Theme")
        if (entryType === "zone")
            return TranslationManager.translate("library.entry.zoneName", "%1 zone").arg(entryZoneName)
        if (entryType === "layout") return TranslationManager.translate("library.entry.layout", "Layout")
        if (entryType === "item")
            return itemContent || getItemDisplayName(entryItemData.type || "")
                || TranslationManager.translate("library.entry.item", "Item")
        return TranslationManager.translate("library.entry.generic", "Library entry")
    }
    Accessible.focusable: true
    Accessible.onPressAction: cardMouseArea.clicked(null)

    MouseArea {
        id: cardMouseArea
        anchors.fill: parent
        onClicked: card.clicked()
        onDoubleClicked: card.doubleClicked()
    }

    signal clicked()
    signal doubleClicked()

    function getItemDisplayName(type) {
        var e = LayoutService.widgetChipNames()[type]
        return e ? TranslationManager.translate(e.key, e.fallback) : type
    }
}
