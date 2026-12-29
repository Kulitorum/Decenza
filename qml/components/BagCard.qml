// Bound: the on-demand dialogs' inline Components read `card`. No delegates here.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Decenza
import "BagName.js" as BagName

// Inventory bag card (bean-bag-inventory). Tapping selects the bag; on a finished
// (dimmed) card it opens the editor. ONE removal action follows the bag's life: delete
// while no shot references it, "Bag finished" once shots exist. Storage still refuses
// deleting a referenced bag, and a brief message covers a stale count.
Rectangle {
    id: card

    component ActionButton: AccessibleButton {
        height: Theme.scaled(36)
        _customFontSize: Theme.captionFont.pixelSize
        leftPadding: Theme.scaled(10)
        rightPadding: Theme.scaled(10)
    }

    property var bag: ({})
    property bool finishedCard: false
    readonly property string historyLabel: [BagName.fullName(bag), BagLifecycleLabels.formatDate(bag?.roastDate)].filter(Boolean).join(" · ")

    readonly property bool selected: !finishedCard && bag && bag.id !== undefined && bag.id === BagService.activeBagId
    readonly property bool hasCanonical: bag && bag.beanBaseId !== undefined && String(bag.beanBaseId).length > 0
    // InventoryBag::cardActions, which the web page renders too.
    readonly property var actions: bag && bag.actions ? bag.actions : []
    function offers(action) { return actions.indexOf(action) >= 0 }

    readonly property var beanBase: {
        if (!bag || !bag.beanBaseData || String(bag.beanBaseData).length === 0) return ({})
        try { return JSON.parse(bag.beanBaseData) } catch (e) {
            // Display can omit a corrupt blob; the host retains its original bytes.
            WebDebugLogger.warn("BeanBase", "BagCard", ["corrupt beanBaseData for bag", bag.id, e].map(String).join(" "))
            return ({})
        }
    }
    readonly property string rawBeanBase: bag && bag.beanBaseData ? String(bag.beanBaseData) : ""
    // A dead link is retained, so "has a link" is not "has one worth using"
    // (BeanBaseBlob::linkIsUsable).
    readonly property bool linkIsUsable:
        BeanUiService.linkIsUsable(rawBeanBase, String(beanBase.link || ""))
    // Manual bags use bag-<rowid>; the cache identity survives a dead product URL.
    readonly property string linkKey: BeanUiService.bagImageKey(
        bag && bag.id !== undefined ? bag.id : 0, canonicalId)

    readonly property string canonicalId: hasCanonical ? String(bag.beanBaseId) : ""
    readonly property string imageKey: linkKey

    // Creation sets the key and completes the card, which would ask twice; `force`
    // asks again for the same key (the service came back, the card was selected).
    property string _inspectedKey: ""
    function inspectLinks(force) {
        // Scrolling past an inactive card must not launch a validation GET.
        // Its thumbnail can still resolve a missing photo. Selection checks the
        // link and reuses any pending or recent photo request.
        if (!selected || !(bag && bag.id > 0 && BeanUiService.ready) || (!force && imageKey === _inspectedKey))
            return
        _inspectedKey = imageKey
        BeanUiService.inspectBagLinks(bag.id)
    }
    Component.onCompleted: inspectLinks(false)
    onImageKeyChanged: inspectLinks(false)
    onSelectedChanged: if (selected) inspectLinks(true)
    Connections {
        target: BeanUiService
        function onStateChanged() { if (BeanUiService.ready) card.inspectLinks(true) }
    }

    // Plain join for accessibility; joinWithBullet (HTML-escaped) for display.
    readonly property bool isTea: !!(bag && String(bag.kind || "") === "tea")
    readonly property var _attrParts: {
        var parts = []
        if (isTea) {
            // Tea (add-recipe-wizard-tea)
            if (beanBase.teaType) parts.push(String(beanBase.teaType))
            if (beanBase.origin) parts.push(String(beanBase.origin))
            if (beanBase.brewTempC) parts.push(String(beanBase.brewTempC) + "°C")
            if (beanBase.steepTime) parts.push(String(beanBase.steepTime))
            return parts
        }
        if (beanBase.origin) parts.push(String(beanBase.origin))
        if (beanBase.variety) parts.push(String(beanBase.variety))
        if (beanBase.process) parts.push(String(beanBase.process))
        return parts
    }
    readonly property string attrLine: _attrParts.join("  ·  ")
    readonly property string attrLineRich: Theme.joinWithBullet(_attrParts)

    readonly property var _metaParts: BagLifecycleLabels.describe(bag ? bag.lifecycleParts : [])
    readonly property string metaLine: _metaParts.join("  ·  ")
    readonly property string metaLineRich: Theme.joinWithBullet(_metaParts)

    readonly property string accessibleSummary: {
        var bits = [(bag && bag.coffeeName) || "", (bag && bag.roasterName) || ""]
            .filter(function(s) { return s.length > 0 })
        if (attrLine.length > 0) bits.push(attrLine)
        if (metaLine.length > 0) bits.push(metaLine)
        if (selected) bits.push(TranslationManager.translate("accessibility.selected", "selected"))
        if (finishedCard) bits.push(TranslationManager.translate("bagcard.accessible.finished", "finished"))
        return bits.join(", ")
    }

    signal editRequested(var bag)
    // Open the edit dialog with the Bean Base search pre-run for this bag.
    signal linkRequested(var bag)
    // Open the new-bag form prefilled from this bag.
    signal restockRequested(var bag)
    signal suggestionsRequested(var bag)

    color: Theme.cardBackgroundColor
    opacity: finishedCard ? 0.7 : 1.0
    radius: Theme.cardRadius
    border.width: selected ? 2 : 1
    border.color: selected ? Theme.primaryColor : Theme.borderColor

    implicitWidth: Theme.scaled(360)
    implicitHeight: cardColumn.implicitHeight + Theme.scaled(24)

    Accessible.ignored: true  // cardTapArea below carries the card's accessibility

    // Built on first open (#1976): two calendars per card made a long finished list
    // take seconds to show.
    OnDemandLoader {
        id: beanDetailsLoader
        sourceComponent: Component {
            BeanBaseDetailsPopup {
                isTea: card.isTea
                beanBaseJson: (card.bag && card.bag.beanBaseData) || ""
                imageKey: card.imageKey
            }
        }
    }

    OnDemandLoader {
        id: thawDateLoader
        sourceComponent: Component {
            DatePickerDialog {
                id: thawDatePicker
                allowFuture: false
                minimumIso: (card.bag && card.bag.frozenDate) || ""
                heading: TranslationManager.translate("bagcard.thawHeading", "When did this portion leave the freezer?")
                onDateSelected: function(dateString) {
                    BagService.requestUpdateBag(card.bag.id, { "defrostDate": dateString })
                }
            }
        }
    }

    OnDemandLoader {
        id: freezeDateLoader
        sourceComponent: Component {
            DatePickerDialog {
                id: freezeDatePicker
                allowFuture: false
                minimumIso: (card.bag && card.bag.roastDate) || ""
                heading: TranslationManager.translate("bagcard.freezeHeading", "When did this bag go into the freezer?")
                onDateSelected: function(dateString) {
                    BagService.requestUpdateBag(card.bag.id, { "freezeDate": dateString })
                }
            }
        }
    }

    // Tap anywhere on the card to select the bag (#1798)
    CardTapArea {
        id: cardTapArea
        enabled: BagService.ready && !BagService.busy
        accessibleName: card.accessibleSummary
        accessibleItem: card
        onAccessibleClicked: {
            if (!card.bag || card.bag.id === undefined)
                return
            if (card.finishedCard)
                card.editRequested(card.bag)
            else
                BagService.requestActivateBag(card.bag.id)
        }
    }

    Timer {
        id: deleteRefusedTimer
        interval: 4000  // UI auto-dismiss (allowed timer use)
        onTriggered: deleteRefusedText.visible = false
    }

    Connections {
        target: BagService
        function onBagDeleted(bagId, success) {
            if (!card.bag || bagId !== card.bag.id || success) return
            deleteRefusedText.visible = true
            deleteRefusedTimer.restart()
            if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled)
                AccessibilityManager.announce(deleteRefusedText.text)
        }
    }

    ColumnLayout {
        id: cardColumn
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: Theme.scaled(12)
        spacing: Theme.scaled(6)

        // Info area
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.scaled(10)

            // Bag photo
            BeanThumbnail {
                Layout.preferredWidth: Theme.scaled(44)
                Layout.preferredHeight: Theme.scaled(44)
                Layout.alignment: Qt.AlignTop
                imageKey: card.imageKey
                fallbackName: (card.bag && card.bag.coffeeName) || ""
                link: card.linkIsUsable ? String(card.beanBase.link) : ""
                legacyImageUrl: card.beanBase.image || ""
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(2)

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(6)

                    ColoredIcon {
                        visible: card.hasCanonical
                        Layout.alignment: Qt.AlignTop
                        source: "qrc:/icons/tick.svg"
                        iconWidth: Theme.scaled(14)
                        iconHeight: Theme.scaled(14)
                        iconColor: Theme.primaryTextColor
                        Accessible.ignored: true
                    }

                    Text {
                        Layout.fillWidth: true
                        text: BagName.shortName(card.bag)
                        font.family: Theme.bodyFont.family
                        font.pixelSize: Theme.subtitleFont.pixelSize
                        font.bold: true
                        color: Theme.textColor
                        elide: Text.ElideRight
                        Accessible.ignored: true
                    }
                }

                Text {
                    Layout.fillWidth: true
                    visible: !!(card.bag && card.bag.coffeeName && card.bag.roasterName)
                    text: (card.bag && card.bag.roasterName) || ""
                    font: Theme.labelFont
                    color: Theme.textSecondaryColor
                    elide: Text.ElideRight
                    Accessible.ignored: true
                }

                // Attribute line
                Text {
                    Layout.fillWidth: true
                    visible: card.attrLine.length > 0
                    text: card.attrLineRich
                    textFormat: Text.StyledText
                    font: Theme.captionFont
                    color: Theme.textSecondaryColor
                    elide: Text.ElideRight
                    Accessible.ignored: true
                }

                // Tasting notes
                Text {
                    Layout.fillWidth: true
                    visible: !!(card.beanBase.tastingNotes)
                    text: card.beanBase.tastingNotes || ""
                    font.family: Theme.captionFont.family
                    font.pixelSize: Theme.captionFont.pixelSize
                    font.italic: true
                    color: Theme.textSecondaryColor
                    elide: Text.ElideRight
                    Accessible.ignored: true
                }

                Text {
                    Layout.fillWidth: true
                    visible: card.metaLine.length > 0
                    text: card.metaLineRich
                    textFormat: Text.StyledText
                    font: Theme.captionFont
                    color: Theme.textColor
                    elide: Text.ElideRight
                    Accessible.ignored: true
                }
            }
        }

        // Delete-refused message (bag has linked shots)
        Tr {
            id: deleteRefusedText
            visible: false
            Layout.fillWidth: true
            key: "bagcard.deleteRefused"
            fallback: "This bag has shots linked to it — use Bag finished instead"
            font: Theme.captionFont
            color: Theme.warningColor
            wrapMode: Text.Wrap
        }

        // Action row. A finished card shows about four of these ten, so each
        // conditional action is built only while the card offers it.
        Flow {
            enabled: BagService.ready && !BagService.busy
            Layout.fillWidth: true
            spacing: Theme.scaled(6)

            ActionButton {
                text: TranslationManager.translate("bagcard.history", "History")
                accessibleName: TranslationManager.translate("bagcard.historyAccessible", "Shot history for %1")
                    .arg(card.historyLabel)
                enabled: card.bag.id > 0
                onClicked: AppShell.shotHistoryRequested({
                    initialFilter: {bagId: card.bag.id, bagLabel: card.historyLabel}
                })
            }

            ActionButton {
                primary: card.finishedCard
                text: TranslationManager.translate("bagcard.restock", "Restock")
                accessibleName: card.isTea
                    ? TranslationManager.translate("bagcard.accessible.restockTea", "Restock this tea")
                    : TranslationManager.translate("bagcard.accessible.restock", "Restock: add a new bag of this coffee")
                onClicked: card.restockRequested(card.bag)
            }

            Loader {
                active: card.offers("restore")
                visible: active
                sourceComponent: Component {
                    ActionButton {
                        text: TranslationManager.translate("bagcard.restore", "Restore")
                        accessibleName: TranslationManager.translate("bagcard.accessible.restore", "Restore: put this bag back in inventory")
                        onClicked: BagService.requestUpdateBag(card.bag.id, { "inInventory": true })
                    }
                }
            }

            Loader {
                active: card.offers("findInBeanBase")
                visible: active
                sourceComponent: Component {
                    ActionButton {
                        text: TranslationManager.translate("bagcard.findInBeanBase", "Find in Bean Base")
                        accessibleName: TranslationManager.translate("bagcard.accessible.findInBeanBase", "Find this coffee in Bean Base and link it")
                        onClicked: card.linkRequested(card.bag)
                    }
                }
            }

            Loader {
                active: card.offers("bagFinished")
                visible: active
                sourceComponent: Component {
                    ActionButton {
                        text: TranslationManager.translate("bagcard.bagFinished", "Bag finished")
                        accessibleName: TranslationManager.translate("bagcard.accessible.bagFinished", "Bag finished: remove this bag from inventory; shot history is kept")
                        onClicked: BagService.requestMarkEmpty(card.bag.id)
                    }
                }
            }

            Loader {
                active: !card.finishedCard && !card.isTea
                        && String((card.bag && card.bag.roasterName) || "") !== ""
                        && String((card.bag && card.bag.coffeeName) || "") !== ""
                visible: active
                sourceComponent: Component {
                    ActionButton {
                        text: TranslationManager.translate("bagcard.suggestions", "Suggestions")
                        accessibleName: TranslationManager.translate("bagcard.accessible.suggestions",
                            "Suggestions: your history and the Visualizer community's for this coffee")
                        onClicked: card.suggestionsRequested(card.bag)
                    }
                }
            }

            StyledIconButton {
                width: Theme.scaled(36)
                height: Theme.scaled(36)
                icon.source: "qrc:/icons/edit.svg"
                accessibleName: TranslationManager.translate("bagcard.accessible.edit", "Edit bag details")
                onClicked: card.editRequested(card.bag)
            }

            Loader {
                active: card.offers("info")
                visible: active
                sourceComponent: Component {
                    StyledIconButton {
                        width: Theme.scaled(36)
                        height: Theme.scaled(36)
                        icon.source: "qrc:/icons/info.svg"
                        accessibleName: card.isTea
                            ? TranslationManager.translate("bagcard.accessible.teaDetails", "Show all tea details")
                            : TranslationManager.translate("bagcard.accessible.details", "Show all bean details")
                        onClicked: (beanDetailsLoader.ensure() as BeanBaseDetailsPopup)?.open()
                    }
                }
            }

            // On an opened bag storage also adds a same-day thaw for the portion
            // still out.
            Loader {
                active: card.offers("freeze")
                visible: active
                sourceComponent: Component {
                    ActionButton {
                        text: TranslationManager.translate("bagcard.freeze", "Freeze")
                        accessibleName: TranslationManager.translate("bagcard.accessible.freeze", "Freeze: pick the date this bag went into the freezer")
                        onClicked: (freezeDateLoader.ensure() as DatePickerDialog)?.openWithDate("")
                    }
                }
            }

            // "" so the picker defaults to today, not any stored defrostDate
            Loader {
                active: card.offers("thaw")
                visible: active
                sourceComponent: Component {
                    ActionButton {
                        text: TranslationManager.translate("bagcard.thaw", "Thaw")
                        accessibleName: TranslationManager.translate("bagcard.accessible.thaw", "Thaw: pick the date the latest portion left the freezer")
                        onClicked: (thawDateLoader.ensure() as DatePickerDialog)?.openWithDate("")
                    }
                }
            }

            Loader {
                active: card.offers("delete")
                visible: active
                sourceComponent: Component {
                    StyledIconButton {
                        width: Theme.scaled(36)
                        height: Theme.scaled(36)
                        icon.source: "qrc:/icons/trash.svg"
                        accessibleName: TranslationManager.translate("bagcard.accessible.delete", "Delete bag")
                        accessibleDescription: TranslationManager.translate("bagcard.accessible.deleteHint", "Deletes this unused bag entirely")
                        onClicked: BagService.requestDeleteBag(card.bag.id)
                    }
                }
            }
        }
    }
}
