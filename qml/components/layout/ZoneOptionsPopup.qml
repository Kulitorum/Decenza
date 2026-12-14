// The choice delegate reads `optRow`; Bound makes it resolvable. The delegate declares
// its one injected role, `modelData`, required, so Bound cannot break role injection.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

// Per-zone options (composable-brew-bar).
DecenzaDialog {
    id: popup

    property string zoneName: ""
    property string zoneLabel: ""

    // Mirrors of the stored options, read on open.
    property string distribution: "packed"
    property string alignment: "center"
    property string zoneStyle: "standard"
    property string itemSize: "compact"
    property bool closeAfterWrite: false

    // The status bar stays fixed, and center zones already render large.
    readonly property bool canSizeItems: zoneName === "lowerMidBar"
        || zoneName.indexOf("top") === 0 || zoneName.indexOf("bottom") === 0

    // A center zone sizes items from a fixed cell (LayoutCenterZone's buttonWidth cap),
    // so no distribution value could change its layout.
    readonly property bool canDistribute: zoneName.indexOf("center") !== 0

    function openForZone(name, label) {
        popup.zoneName = name
        popup.zoneLabel = label
        popup.distribution = LayoutService.getZoneOption(name, "distribution", "packed")
        popup.alignment = LayoutService.getZoneOption(name, "alignment", "center")
        popup.zoneStyle = LayoutService.getZoneOption(name, "style", "standard")
        popup.itemSize = LayoutService.getZoneOption(name, "itemSize", "compact")
        popup.open()
    }

    function setOption(key, value) {
        layoutWrite.submit("setZoneOption", { zoneName: popup.zoneName, key: key, value: value }, -1)
    }

    function refreshOptions() {
        popup.distribution = LayoutService.getZoneOption(popup.zoneName, "distribution", "packed")
        popup.alignment = LayoutService.getZoneOption(popup.zoneName, "alignment", "center")
        popup.zoneStyle = LayoutService.getZoneOption(popup.zoneName, "style", "standard")
        popup.itemSize = LayoutService.getZoneOption(popup.zoneName, "itemSize", "compact")
    }

    function applyPreset(items, options) {
        closeAfterWrite = true
        layoutWrite.submit("applyZonePreset", {
            zoneName: popup.zoneName,
            items: items,
            options: options
        }, -1)
    }

    function choicesFor(key, labels) {
        var values = LayoutService.zoneOptionValues(key)
        var result = []
        for (let i = 0; i < values.length; ++i)
            result.push({ value: values[i], label: labels[i] || values[i] })
        return result
    }

    // The PR Kulitorum/Decenza#1364 view.
    function populateBrewBar() {
        var items = [
            { type: "profileName",      id: "lmb_profile" },
            { type: "scaleWeight",      id: "lmb_scale", dataMode: "contextAware", displayMode: "icon" },
            { type: "ratioQuickSelect", id: "lmb_ratio" },
            { type: "doseWeight",       id: "lmb_dose" },
            { type: "milkWeight",       id: "lmb_milk" }
        ]
        var options = { style: "accentBar" }
        if (popup.canDistribute) {
            options.distribution = "equalWidth"
        }
        applyPreset(items, options)
    }

    // The PR Kulitorum/Decenza#1362 view.
    function populateCompactStatusBar() {
        var items = [
            { type: "machineStatus",    id: "csb_status", displayMode: "icon" },
            { type: "temperature",      id: "csb_grouptemp", displayMode: "icon" },
            { type: "steamTemperature", id: "csb_steamtemp", displayMode: "icon" },
            { type: "spacer",           id: "csb_sp1" },
            { type: "sleep",            id: "csb_sleep" },
            { type: "spacer",           id: "csb_sp2" },
            { type: "scaleWeight",      id: "csb_scale", displayMode: "icon" },
            { type: "batteryLevel",     id: "csb_battery" }
        ]
        var options = { distribution: "packed", alignment: "center", style: "standard" }
        // Spacers centre Sleep only with packed distribution; reset what a previous preset left.
        applyPreset(items, options)
    }

    LayoutWrite {
        id: layoutWrite
        onFailed: message => {
            layoutToast.show(message)
            popup.closeAfterWrite = false
            popup.refreshOptions()
        }
        onFinished: function(requestId, operation, success, reason) {
            popup.refreshOptions()
            if (!success) {
                popup.closeAfterWrite = false
                return
            }
            if (popup.closeAfterWrite) {
                popup.closeAfterWrite = false
                popup.close()
            }
        }
    }
    StatusToast { id: layoutToast; parent: Overlay.overlay; error: true }

    modal: true
    closePolicy: layoutWrite.busy ? Dialog.NoAutoClose : Dialog.CloseOnEscape | Dialog.CloseOnPressOutside
    parent: Overlay.overlay
    x: Math.round((parent.width - width) / 2)
    y: Math.round((parent.height - height) / 2)
    width: Math.min(Theme.scaled(480), parent.width - Theme.spacingLarge * 2)
    // Capped so every row stays reachable on short screens; zoneFlick scrolls the rest.
    height: Math.min(implicitHeight, parent.height * 0.85)
    padding: Theme.spacingMedium

    background: Rectangle {
        color: Theme.surfaceColor
        radius: Theme.cardRadius
        border.color: Theme.borderColor
        border.width: 1
    }

    component OptionRow: ColumnLayout {
        id: optRow
        property string title
        property string current
        property var choices   // [{value, label}]
        signal picked(string value)
        Layout.fillWidth: true
        spacing: Theme.scaled(4)
        Text {
            text: optRow.title
            color: Theme.textSecondaryColor
            font: Theme.labelFont
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingSmall
            Repeater {
                model: optRow.choices
                delegate: Rectangle {
                    id: choiceCell
                    required property var modelData
                    readonly property bool sel: optRow.current === modelData.value
                    Layout.fillWidth: true
                    Layout.preferredHeight: Theme.scaled(40)
                    radius: Theme.buttonRadius
                    color: sel ? Theme.primaryColor : "transparent"
                    border.color: sel ? Theme.primaryColor : Theme.borderColor
                    border.width: 1
                    Accessible.role: Accessible.Button
                    Accessible.name: modelData.label
                    Accessible.focusable: true
                    Accessible.onPressAction: choiceMa.clicked(null)
                    Text {
                        anchors.centerIn: parent
                        text: choiceCell.modelData.label
                        color: choiceCell.sel ? Theme.primaryContrastColor : Theme.textColor
                        font: Theme.labelFont
                    }
                    MouseArea {
                        id: choiceMa
                        anchors.fill: parent
                        onClicked: optRow.picked(choiceCell.modelData.value)
                    }
                }
            }
        }
    }

    contentItem: ColumnLayout {
        enabled: !layoutWrite.busy
        spacing: Theme.spacingMedium

        Text {
            text: TranslationManager.translate("layoutEditor.zoneOptionsTitle", "%1 options").arg(popup.zoneLabel)
            color: Theme.textColor
            font.pixelSize: Theme.scaled(20)
            font.bold: true
        }

        Flickable {
            id: zoneFlick
            Layout.fillWidth: true
            Layout.fillHeight: true
            implicitHeight: zoneCol.implicitHeight
            contentWidth: width
            contentHeight: zoneCol.implicitHeight
            clip: true
            flickableDirection: Flickable.VerticalFlick
            boundsBehavior: Flickable.StopAtBounds

            ScrollBar.vertical: ScrollBar {
                policy: zoneFlick.contentHeight > zoneFlick.height
                    ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            }

            ColumnLayout {
                id: zoneCol
                width: zoneFlick.width - zoneFlick.ScrollBar.vertical.width
                spacing: Theme.spacingMedium

                OptionRow {
                    visible: popup.canDistribute
                    title: TranslationManager.translate("layoutEditor.zoneDistribution", "Distribution")
                    current: popup.distribution
                    choices: popup.choicesFor("distribution", [
                        TranslationManager.translate("layoutEditor.distPacked", "Packed"),
                        TranslationManager.translate("layoutEditor.distEqual", "Equal width"),
                        TranslationManager.translate("layoutEditor.distSpaced", "Spaced")
                    ])
                    onPicked: function(v) { popup.distribution = v; popup.setOption("distribution", v) }
                }

                OptionRow {
                    title: TranslationManager.translate("layoutEditor.zoneAlignment", "Alignment")
                    current: popup.alignment
                    choices: popup.choicesFor("alignment", [
                        TranslationManager.translate("layoutEditor.alignLeft", "Left"),
                        TranslationManager.translate("layoutEditor.alignCenter", "Center"),
                        TranslationManager.translate("layoutEditor.alignRight", "Right")
                    ])
                    onPicked: function(v) { popup.alignment = v; popup.setOption("alignment", v) }
                }

                OptionRow {
                    title: TranslationManager.translate("layoutEditor.zoneStyle", "Style")
                    current: popup.zoneStyle
                    choices: popup.choicesFor("style", [
                        TranslationManager.translate("layoutEditor.styleStandard", "Standard"),
                        TranslationManager.translate("layoutEditor.styleSurface", "Surface"),
                        TranslationManager.translate("layoutEditor.styleAccent", "Accent bar")
                    ])
                    onPicked: function(v) { popup.zoneStyle = v; popup.setOption("style", v) }
                }

                OptionRow {
                    visible: popup.canSizeItems
                    title: TranslationManager.translate("layoutEditor.zoneItemSize", "Item size")
                    current: popup.itemSize
                    choices: popup.choicesFor("itemSize", [
                        TranslationManager.translate("layoutEditor.itemSizeCompact", "Compact"),
                        TranslationManager.translate("layoutEditor.itemSizeLarge", "Large")
                    ])
                    onPicked: function(v) { popup.itemSize = v; popup.setOption("itemSize", v) }
                }

                // Populate presets
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(4)
                    Text {
                        text: TranslationManager.translate("layoutEditor.zonePopulate", "Populate")
                        color: Theme.textSecondaryColor
                        font: Theme.labelFont
                    }
                    Rectangle {
                        // Brew bar: brew readouts don't belong on the all-pages status bar.
                        visible: popup.zoneName !== "statusBar"
                        Layout.fillWidth: true
                        Layout.preferredHeight: Theme.scaled(44)
                        radius: Theme.buttonRadius
                        color: brewMa.pressed ? Qt.darker(Theme.primaryColor, 1.15) : Theme.primaryColor
                        Accessible.role: Accessible.Button
                        Accessible.name: TranslationManager.translate("layoutEditor.populateBrewBar", "Fill with Brew bar")
                        Accessible.focusable: true
                        Accessible.onPressAction: brewMa.clicked(null)
                        Text {
                            anchors.centerIn: parent
                            text: TranslationManager.translate("layoutEditor.populateBrewBar", "Fill with Brew bar")
                            color: Theme.primaryContrastColor
                            font: Theme.bodyFont
                        }
                        MouseArea { id: brewMa; anchors.fill: parent; onClicked: popup.populateBrewBar() }
                    }

                    // Compact status bar: status bar only.
                    Rectangle {
                        visible: popup.zoneName === "statusBar"
                        Layout.fillWidth: true
                        Layout.preferredHeight: Theme.scaled(44)
                        radius: Theme.buttonRadius
                        color: csbMa.pressed ? Qt.darker(Theme.primaryColor, 1.15) : Theme.primaryColor
                        Accessible.role: Accessible.Button
                        Accessible.name: TranslationManager.translate("layoutEditor.populateCompactStatusBar", "Fill with Compact status bar")
                        Accessible.focusable: true
                        Accessible.onPressAction: csbMa.clicked(null)
                        Text {
                            anchors.centerIn: parent
                            text: TranslationManager.translate("layoutEditor.populateCompactStatusBar", "Fill with Compact status bar")
                            color: Theme.primaryContrastColor
                            font: Theme.bodyFont
                        }
                        MouseArea { id: csbMa; anchors.fill: parent; onClicked: popup.populateCompactStatusBar() }
                    }

                    // Reset to default
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Theme.scaled(44)
                        radius: Theme.buttonRadius
                        color: resetMa.pressed ? Qt.lighter(Theme.surfaceColor, 1.3) : "transparent"
                        border.color: Theme.borderColor
                        border.width: 1
                        Accessible.role: Accessible.Button
                        Accessible.name: TranslationManager.translate("layoutEditor.resetZone", "Reset to default")
                        Accessible.focusable: true
                        Accessible.onPressAction: resetMa.clicked(null)
                        Text {
                            anchors.centerIn: parent
                            text: TranslationManager.translate("layoutEditor.resetZone", "Reset to default")
                            color: Theme.textColor
                            font: Theme.bodyFont
                        }
                        MouseArea {
                            id: resetMa
                            anchors.fill: parent
                            onClicked: {
                                popup.closeAfterWrite = true
                                layoutWrite.submit("resetZoneToDefault", { zoneName: popup.zoneName }, -1)
                            }
                        }
                    }

                    // Clear zone
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Theme.scaled(44)
                        radius: Theme.buttonRadius
                        color: clearMa.pressed ? Qt.rgba(Theme.errorColor.r, Theme.errorColor.g, Theme.errorColor.b, 0.15) : "transparent"
                        border.color: Theme.errorColor
                        border.width: 1
                        Accessible.role: Accessible.Button
                        Accessible.name: TranslationManager.translate("layoutEditor.clearZone", "Clear zone")
                        Accessible.focusable: true
                        Accessible.onPressAction: clearMa.clicked(null)
                        Text {
                            anchors.centerIn: parent
                            text: TranslationManager.translate("layoutEditor.clearZone", "Clear zone")
                            color: Theme.errorColor
                            font: Theme.bodyFont
                        }
                        MouseArea {
                            id: clearMa
                            anchors.fill: parent
                            onClicked: {
                                popup.closeAfterWrite = true
                                layoutWrite.submit("setZoneItems", { zoneName: popup.zoneName, items: [] }, -1)
                            }
                        }
                    }
                }
            }
        }
    }
}
