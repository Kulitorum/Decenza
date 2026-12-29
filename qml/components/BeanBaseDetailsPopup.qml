// The delegate declares its model role required.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

// Every cached attribute of a beanBaseJson blob. Shot pages pass the per-shot
// snapshot, so a historical shot shows the bean it was pulled with.
DecenzaDialog {
    id: root

    // A parse failure renders an empty body.
    property bool isTea: false
    property string beanBaseJson: ""
    readonly property var bean: {
        if (!beanBaseJson || beanBaseJson.length === 0) return ({})
        try { return JSON.parse(beanBaseJson) } catch (e) { return ({}) }
    }

    function fieldOrEmpty(key) { return bean[key] !== undefined && bean[key] !== null ? String(bean[key]) : "" }
    // A dead URL is kept on the bag, so the row still shows it but says it no
    // longer resolves.
    readonly property bool linkIsDead:
        fieldOrEmpty("link").length > 0
        && !BeanUiService.linkIsUsable(root.beanBaseJson, fieldOrEmpty("link"))

    // From the on-disk image cache (the product page's og:image); a legacy blob's
    // `image` URL is the fallback.
    property string cachedImagePath: ""
    // A manual bag's host passes "bag-<rowid>" (add-bag-detail-editing).
    property string imageKey: fieldOrEmpty("id")

    onAboutToShow: {
        if (imageKey.length === 0) {
            cachedImagePath = ""
            return
        }
        cachedImagePath = BeanUiService.bagImagePath(imageKey)
        if (cachedImagePath.length === 0)
            BeanUiService.ensureBagImage(imageKey, fieldOrEmpty("roastName"),
                                                  root.linkIsDead ? "" : fieldOrEmpty("link"))
    }

    Connections {
        target: BeanUiService
        function onBagImageReady(id, path) {
            if (root.visible && id === root.imageKey)
                root.cachedImagePath = path
        }
    }

    readonly property string elevationText: {
        // Legacy Bean Base blobs carry a numeric min/max pair instead of a string.
        if (bean.elevation) return String(bean.elevation)
        const lo = Number(bean.minElevationM || 0)
        const hi = Number(bean.maxElevationM || 0)
        if (lo > 0 && hi > 0 && hi !== lo) return lo + "–" + hi + " m"
        if (lo > 0) return lo + " m"
        if (hi > 0) return hi + " m"
        return ""
    }

    anchors.centerIn: Overlay.overlay
    width: Math.min(Theme.scaled(520), Overlay.overlay ? Overlay.overlay.width - Theme.scaled(40) : Theme.scaled(520))
    height: Math.min(contentColumn.implicitHeight + Theme.scaled(60), Overlay.overlay ? Overlay.overlay.height - Theme.scaled(80) : Theme.scaled(600))
    modal: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    padding: Theme.scaled(20)

    background: Rectangle {
        color: Theme.surfaceColor
        radius: Theme.cardRadius
        border.color: Theme.borderColor
        border.width: 1
    }

    contentItem: Flickable {
        // Accessible.* must attach to an Item, which a Popup is not.
        Accessible.role: Accessible.Dialog
        Accessible.name: {
            var title = root.isTea
                ? TranslationManager.translate("changebeans.form.teaDetails", "Tea details")
                : TranslationManager.translate("beanbase.details.title", "Bean details")
            var parts = [root.fieldOrEmpty("roastName"), root.fieldOrEmpty("roasterName")]
                .filter(function(p) { return p.length > 0 })
            return parts.length > 0 ? title + ": " + parts.join(", ") : title
        }
        contentHeight: contentColumn.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        ColumnLayout {
            id: contentColumn
            width: parent.width
            spacing: Theme.scaled(10)

            // Title row
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(8)

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(2)

                    Text {
                        Layout.fillWidth: true
                        text: root.fieldOrEmpty("roastName")
                        color: Theme.textColor
                        font.pixelSize: Theme.scaled(18)
                        font.bold: true
                        wrapMode: Text.WordWrap
                        Accessible.ignored: true  // in the dialog name
                    }
                    Text {
                        Layout.fillWidth: true
                        text: root.fieldOrEmpty("roasterName")
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.scaled(14)
                        wrapMode: Text.WordWrap
                        Accessible.ignored: true  // in the dialog name
                    }
                }

                AccessibleButton {
                    text: TranslationManager.translate("common.button.close", "Close")
                    accessibleName: TranslationManager.translate("common.accessibility.dismissDialog", "Dismiss dialog")
                    onClicked: root.close()
                }
            }

            // Sold-out advisory
            Text {
                visible: root.bean.soldout === true
                text: TranslationManager.translate("beanbase.details.soldout", "Marked sold out at the roaster")
                color: Theme.errorColor
                font.pixelSize: Theme.scaled(12)
            }

            // Bag photo
            Image {
                id: bagImage
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: Math.min(Theme.scaled(220), contentColumn.width)
                Layout.preferredHeight: status === Image.Ready
                    ? Layout.preferredWidth * (implicitHeight / Math.max(1, implicitWidth))
                    : 0
                visible: status === Image.Ready
                source: root.cachedImagePath.length > 0
                    ? root.cachedImagePath
                    : root.fieldOrEmpty("image")
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                Accessible.ignored: true
            }

            // Attribute grid
            GridLayout {
                Layout.fillWidth: true
                columns: 2
                columnSpacing: Theme.scaled(16)
                rowSpacing: Theme.scaled(6)

                component AttrLabel: Text {
                    color: Theme.textSecondaryColor
                    font.pixelSize: Theme.scaled(13)
                }
                component AttrValue: Text {
                    Layout.fillWidth: true
                    color: Theme.textColor
                    font.pixelSize: Theme.scaled(13)
                    wrapMode: Text.WordWrap
                }

                AttrLabel { text: TranslationManager.translate("beanbase.details.origin", "Origin"); visible: root.fieldOrEmpty("origin").length > 0 }
                AttrValue { text: root.fieldOrEmpty("origin"); visible: root.fieldOrEmpty("origin").length > 0 }

                AttrLabel { text: TranslationManager.translate("beanbase.details.region", "Region"); visible: root.fieldOrEmpty("region").length > 0 }
                AttrValue { text: root.fieldOrEmpty("region"); visible: root.fieldOrEmpty("region").length > 0 }

                AttrLabel { text: TranslationManager.translate("changebeans.details.teaType", "Type"); visible: root.isTea && root.fieldOrEmpty("teaType").length > 0 }
                AttrValue { text: root.fieldOrEmpty("teaType"); visible: root.isTea && text.length > 0 }

                AttrLabel { text: TranslationManager.translate("changebeans.details.garden", "Garden"); visible: root.isTea && root.fieldOrEmpty("garden").length > 0 }
                AttrValue { text: root.fieldOrEmpty("garden"); visible: root.isTea && text.length > 0 }

                AttrLabel { text: TranslationManager.translate("changebeans.details.cultivar", "Cultivar"); visible: root.isTea && root.fieldOrEmpty("cultivar").length > 0 }
                AttrValue { text: root.fieldOrEmpty("cultivar"); visible: root.isTea && text.length > 0 }

                AttrLabel { text: TranslationManager.translate("beanbase.details.harvest", "Harvest"); visible: root.isTea && root.fieldOrEmpty("flush").length > 0 }
                AttrValue { text: root.fieldOrEmpty("flush"); visible: root.isTea && text.length > 0 }

                AttrLabel { text: TranslationManager.translate("changebeans.details.brewTemp", "Brew temp (°C)"); visible: root.isTea && root.fieldOrEmpty("brewTempC").length > 0 }
                AttrValue { text: root.fieldOrEmpty("brewTempC"); visible: root.isTea && text.length > 0 }

                AttrLabel { text: TranslationManager.translate("changebeans.details.leafRatio", "Leaf (g/100ml)"); visible: root.isTea && root.fieldOrEmpty("leafGramsPer100Ml").length > 0 }
                AttrValue { text: root.fieldOrEmpty("leafGramsPer100Ml"); visible: root.isTea && text.length > 0 }

                AttrLabel { text: TranslationManager.translate("changebeans.details.steepTime", "Steep time"); visible: root.isTea && root.fieldOrEmpty("steepTime").length > 0 }
                AttrValue { text: root.fieldOrEmpty("steepTime"); visible: root.isTea && text.length > 0 }

                AttrLabel { text: TranslationManager.translate("beanbase.details.farm", "Farm"); visible: root.fieldOrEmpty("farm").length > 0 }
                AttrValue { text: root.fieldOrEmpty("farm"); visible: root.fieldOrEmpty("farm").length > 0 }

                AttrLabel { text: TranslationManager.translate("beanbase.details.producer", "Producer"); visible: root.fieldOrEmpty("producer").length > 0 }
                AttrValue { text: root.fieldOrEmpty("producer"); visible: root.fieldOrEmpty("producer").length > 0 }

                AttrLabel { text: TranslationManager.translate("beanbase.details.variety", "Variety"); visible: root.fieldOrEmpty("variety").length > 0 }
                AttrValue { text: root.fieldOrEmpty("variety"); visible: root.fieldOrEmpty("variety").length > 0 }

                AttrLabel { text: TranslationManager.translate("beanbase.details.process", "Process"); visible: root.fieldOrEmpty("process").length > 0 }
                AttrValue { text: root.fieldOrEmpty("process"); visible: root.fieldOrEmpty("process").length > 0 }

                AttrLabel { text: TranslationManager.translate("beanbase.details.elevation", "Elevation"); visible: root.elevationText.length > 0 }
                AttrValue { text: root.elevationText; visible: root.elevationText.length > 0 }

                AttrLabel { text: TranslationManager.translate("beanbase.details.roastLevel", "Roast level"); visible: root.fieldOrEmpty("degree").length > 0 }
                AttrValue { text: root.fieldOrEmpty("degree"); visible: root.fieldOrEmpty("degree").length > 0 }

                AttrLabel { text: TranslationManager.translate("beanbase.details.beanType", "Roasted for"); visible: root.fieldOrEmpty("beanType").length > 0 }
                AttrValue { text: root.fieldOrEmpty("beanType"); visible: root.fieldOrEmpty("beanType").length > 0 }

                AttrLabel { text: TranslationManager.translate("beanbase.details.harvest", "Harvest"); visible: root.fieldOrEmpty("harvest").length > 0 }
                AttrValue { text: root.fieldOrEmpty("harvest"); visible: root.fieldOrEmpty("harvest").length > 0 }

                AttrLabel { text: TranslationManager.translate("beanbase.details.qualityScore", "Quality score"); visible: root.fieldOrEmpty("qualityScore").length > 0 }
                AttrValue { text: root.fieldOrEmpty("qualityScore"); visible: root.fieldOrEmpty("qualityScore").length > 0 }

                AttrLabel { text: TranslationManager.translate("beanbase.details.placeOfPurchase", "Purchased at"); visible: root.fieldOrEmpty("placeOfPurchase").length > 0 }
                AttrValue { text: root.fieldOrEmpty("placeOfPurchase"); visible: root.fieldOrEmpty("placeOfPurchase").length > 0 }
            }

            // Tasting tag chips
            Flow {
                Layout.fillWidth: true
                spacing: Theme.scaled(6)
                visible: Array.isArray(root.bean.tastingTags) && root.bean.tastingTags.length > 0

                Repeater {
                    model: Array.isArray(root.bean.tastingTags) ? root.bean.tastingTags : []
                    delegate: Rectangle {
                        id: tagChip

                        required property var modelData

                        width: chipText.implicitWidth + Theme.scaled(16)
                        height: chipText.implicitHeight + Theme.scaled(8)
                        radius: height / 2
                        color: Theme.backgroundColor
                        border.color: Theme.borderColor
                        border.width: 1

                        Text {
                            id: chipText
                            anchors.centerIn: parent
                            text: tagChip.modelData
                            color: Theme.textColor
                            font.pixelSize: Theme.scaled(12)
                        }
                    }
                }
            }

            // Roaster's tasting notes / description
            Text {
                Layout.fillWidth: true
                visible: root.fieldOrEmpty("tastingNotes").length > 0
                text: root.fieldOrEmpty("tastingNotes")
                color: Theme.textColor
                font.pixelSize: Theme.scaled(13)
                font.italic: true
                wrapMode: Text.WordWrap
            }
            Text {
                Layout.fillWidth: true
                visible: root.fieldOrEmpty("description").length > 0
                      && root.fieldOrEmpty("description") !== root.fieldOrEmpty("tastingNotes")
                text: root.fieldOrEmpty("description")
                color: Theme.textSecondaryColor
                font.pixelSize: Theme.scaled(12)
                wrapMode: Text.WordWrap
            }

            // Product link. A plain Item so the AccessibleMouseArea can anchor-fill
            // it: anchors on a direct child of a ColumnLayout are undefined behaviour.
            Item {
                Layout.fillWidth: true
                visible: root.fieldOrEmpty("link").length > 0
                implicitHeight: productLink.implicitHeight

                ColumnLayout {
                    id: productLink
                    anchors.left: parent.left
                    anchors.right: parent.right
                    spacing: Theme.scaled(1)

                    Text {
                        Layout.fillWidth: true
                        text: root.isTea
                            ? (root.linkIsDead
                                ? TranslationManager.translate("beanbase.details.teaPageGone", "Vendor’s page no longer responds")
                                : TranslationManager.translate("beanbase.details.viewTea", "View at vendor"))
                            : root.linkIsDead
                            ? TranslationManager.translate("beanbase.details.pageGone",
                                "Roaster's page no longer responds")
                            : TranslationManager.translate("beanbase.details.viewAtRoaster", "View at roaster")
                        color: root.linkIsDead ? Theme.textSecondaryColor : Theme.primaryTextColor
                        font.pixelSize: Theme.scaled(13)
                        Accessible.ignored: true  // accessibleItem; node carried by AccessibleMouseArea
                    }
                    Text {
                        Layout.fillWidth: true
                        text: root.fieldOrEmpty("link")
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.scaled(11)
                        elide: Text.ElideMiddle
                        Accessible.ignored: true
                    }
                }

                AccessibleMouseArea {
                    anchors.fill: parent
                    accessibleName: root.isTea
                        ? TranslationManager.translate("beanbase.details.teaLink", "View tea on the vendor’s website. Opens web browser")
                        : TranslationManager.translate("beaninfo.beanbase.openUrlAccessible", "View bean at roaster website. Opens web browser")
                    accessibleItem: productLink
                    onAccessibleClicked: Qt.openUrlExternally(root.fieldOrEmpty("link"))
                }
            }
        }
    }
}
