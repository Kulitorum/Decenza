// Bound lets the colour-category, swatch and preset delegates resolve this file's ids.
// Each must declare every injected role it uses required, or Bound stops role injection
// and the colour list and preset row render blank at runtime, silently.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

KeyboardAwareContainer {
    id: themesTab
    textFields: [hexField]

    property string pendingClipboardRequestId: ""
    property string pendingClipboardOperation: ""
    property string pendingClipboardColorName: ""
    property string pendingClipboardPalette: ""
    property int pendingClipboardRevision: -1
    property string clipboardMessage: ""
    property bool clipboardPasteFallback: false
    property bool clipboardCopySucceeded: false

    property string pendingThemeRequestId: ""
    property string pendingThemeOperation: ""
    readonly property bool themeOperationBusy: pendingThemeRequestId.length > 0
        || paletteWriteRequestId.length > 0 || hasPaletteDraft
        || pendingClipboardRequestId.length > 0

    function startClipboardOperation(operation) {
        if (pendingClipboardRequestId.length > 0)
            return false
        const requestId = LocalClipboard.newRequestId()
        pendingClipboardRequestId = requestId
        pendingClipboardOperation = operation
        clipboardMessage = ""
        if (operation === "readText") {
            pendingClipboardColorName = selectedColorName
            pendingClipboardPalette = editingPalette
            pendingClipboardRevision = ThemeManagementService.revision
        }
        if (operation === "writeText")
            clipboardCopySucceeded = false
        const accepted = operation === "writeText"
            ? LocalClipboard.writeText(requestId, hexField.text)
            : LocalClipboard.readText(requestId)
        if (!accepted) {
            pendingClipboardRequestId = ""
            pendingClipboardOperation = ""
            clipboardMessage = TranslationManager.translate("settings.themes.clipboardRequestFailed",
                                                             "Could not start clipboard access.")
            return false
        }
        return true
    }

    function clipboardFailureText(operation, reason) {
        if (reason === "unsupported")
            return TranslationManager.translate("settings.themes.clipboardUnavailable",
                                                "This browser does not allow clipboard access here.")
        if (reason === "NotAllowedError" || reason === "SecurityError")
            return TranslationManager.translate("settings.themes.clipboardDenied",
                                                "Clipboard access was denied by the browser.")
        if (reason === "tooLarge")
            return TranslationManager.translate("settings.themes.clipboardTooLarge",
                                                "Clipboard text is too large to read safely.")
        return operation === "readText"
            ? TranslationManager.translate("settings.themes.clipboardReadFailed", "Could not read the clipboard.")
            : TranslationManager.translate("settings.themes.clipboardWriteFailed", "Could not copy to the clipboard.")
    }

    function applyClipboardColor(value) {
        var hex = String(value || "").trim()
        if (/^[0-9a-fA-F]{6}$/.test(hex))
            hex = "#" + hex
        if (!/^#[0-9a-fA-F]{6}$/.test(hex)) {
            clipboardMessage = TranslationManager.translate("settings.themes.clipboardInvalidColor",
                                                             "Clipboard text is not a six-digit hex color.")
            return false
        }
        hexField.text = hex
        _selecting = true
        colorEditor.setColor(hex)
        _selecting = false
        applyColorChange(colorEditor.color)
        return true
    }

    Connections {
        target: LocalClipboard
        function onOperationCompleted(requestId, operation, success, text, reason) {
            if (requestId !== themesTab.pendingClipboardRequestId
                    || operation !== themesTab.pendingClipboardOperation)
                return
            themesTab.pendingClipboardRequestId = ""
            themesTab.pendingClipboardOperation = ""
            if (!success) {
                themesTab.clipboardMessage = themesTab.clipboardFailureText(operation, reason)
                if (operation === "readText")
                    themesTab.clipboardPasteFallback = true
                return
            }
            themesTab.clipboardMessage = ""
            if (operation === "readText") {
                themesTab.clipboardPasteFallback = false
                if (themesTab.selectedColorName !== themesTab.pendingClipboardColorName
                        || themesTab.editingPalette !== themesTab.pendingClipboardPalette
                        || ThemeManagementService.revision !== themesTab.pendingClipboardRevision) {
                    themesTab.clipboardMessage = TranslationManager.translate(
                        "settings.themes.clipboardTargetChanged",
                        "The selected color changed before clipboard access finished. Try again.")
                    return
                }
                themesTab.applyClipboardColor(text)
            } else {
                themesTab.clipboardCopySucceeded = true
                copyResetTimer.restart()
            }
        }
    }

    function themeErrorMessage(reason) {
        if (reason === "conflict")
            return TranslationManager.translate("settings.themes.conflict", "Themes changed while this action was open. Try again.")
        if (reason === "invalidOperationOrName")
            return TranslationManager.translate("settings.themes.invalidOperation", "The theme name is invalid or the theme can no longer be changed.")
        if (reason === "disconnected" || reason === "unavailable")
            return TranslationManager.translate("common.settingsNotReady", "Settings are not connected yet.")
        if (reason === "invalidColor")
            return TranslationManager.translate("settings.themes.invalidColor", "The selected color could not be applied.")
        return TranslationManager.translate("common.operationFailed", "Operation failed")
    }

    function executeThemeOperation(operation, name, expectedRevision, settingArguments) {
        if (!ThemeManagementService.ready) {
            themeOperationFailed(TranslationManager.translate("common.settingsNotReady", "Settings are not connected yet."))
            return ""
        }
        if (themeOperationBusy) {
            themeOperationFailed(hasPaletteDraft
                ? TranslationManager.translate("settings.themes.pendingColorDraft", "Retry or discard the unfinished color change first.")
                : TranslationManager.translate("settings.themes.operationPending", "Wait for the current theme operation to finish."))
            return ""
        }
        const requestId = ThemeManagementService.newRequestId()
        pendingThemeRequestId = requestId
        pendingThemeOperation = operation
        const returnedId = settingArguments === undefined
            ? ThemeManagementService.execute(operation, name, expectedRevision, requestId)
            : ThemeManagementService.executeSetting(operation, settingArguments, expectedRevision, requestId)
        if (returnedId !== requestId) {
            pendingThemeRequestId = ""
            pendingThemeOperation = ""
            themeOperationFailed(TranslationManager.translate("common.operationFailed", "Operation failed"))
            return ""
        }
        return requestId
    }

    Connections {
        target: ThemeManagementService
        function onOperationCompleted(requestId, operation, success, revision, result, reason) {
            if (requestId === themesTab.paletteWriteRequestId && operation === "setPaletteColor") {
                themesTab.paletteWriteRequestId = ""
                if (success) {
                    themesTab.replaceDraftsFromService(result.palettes)
                    themesTab.pendingPaletteMode = ""
                    themesTab.pendingPaletteColorName = ""
                    themesTab.pendingPaletteColorValue = ""
                } else {
                    themesTab.mergeDraftWithService(themesTab.pendingPaletteMode,
                                                    themesTab.pendingPaletteColorName,
                                                    themesTab.pendingPaletteColorValue,
                                                    result.palettes)
                    themesTab.themeOperationFailed(themesTab.themeErrorMessage(reason))
                }
                themesTab.selectColor(themesTab.selectedColorName)
                return
            }
            if (requestId === themesTab.pendingThemeRequestId
                    && operation === themesTab.pendingThemeOperation) {
                themesTab.pendingThemeRequestId = ""
                themesTab.pendingThemeOperation = ""
                if (success) {
                    if (operation === "random")
                        themesTab.replaceDraftsFromService(result.palettes)
                } else {
                    themesTab.themeOperationFailed(themesTab.themeErrorMessage(reason))
                }
            }
        }
    }

    property string selectedColorName: "primaryColor"
    property color selectedColorValue: Theme.primaryColor
    property string editingPalette: ThemeManagementService.darkMode ? "dark" : "light"
    property var paletteDrafts: ({ dark: {}, light: {} })
    property string paletteWriteRequestId: ""
    property string pendingPaletteMode: ""
    property string pendingPaletteColorName: ""
    property string pendingPaletteColorValue: ""
    property bool hasPaletteDraft: false
    property bool lastServiceDarkMode: ThemeManagementService.darkMode

    property var colorDefinitions: [
        { category: TranslationManager.translate("settings.themes.category.coreui", "Core UI"), colors: [
            { name: "backgroundColor", display: TranslationManager.translate("settings.themes.color.backgroundColor", "Background"),
              about: TranslationManager.translate("settings.themes.about.backgroundColor", "The page behind everything.") },
            { name: "surfaceColor", display: TranslationManager.translate("settings.themes.name.surfaceColor", "Cards & Panels"),
              about: TranslationManager.translate("settings.themes.about.surfaceColor", "Cards, dialogs and the top bar.") },
            { name: "primaryColor", display: TranslationManager.translate("settings.themes.name.primaryColor", "Buttons & Selection"),
              about: TranslationManager.translate("settings.themes.about.primaryColor", "Main buttons, home tiles, selected items and switches.") },
            { name: "primaryContrastColor", display: TranslationManager.translate("settings.themes.name.primaryContrastColor", "Text on Buttons"),
              about: TranslationManager.translate("settings.themes.about.primaryContrastColor", "Text and icons on buttons and selected items. Also links, when Buttons & Selection is too pale to read.") },
            { name: "secondaryColor", display: TranslationManager.translate("settings.themes.name.secondaryColor", "Steam Puffing"),
              about: TranslationManager.translate("settings.themes.about.secondaryColor", "The puffing status on the Steam page.") },
            { name: "textColor", display: TranslationManager.translate("settings.themes.color.textColor", "Text"),
              about: TranslationManager.translate("settings.themes.about.textColor", "Main text on pages and cards.") },
            { name: "textSecondaryColor", display: TranslationManager.translate("settings.themes.name.textSecondaryColor", "Dimmed Text"),
              about: TranslationManager.translate("settings.themes.about.textSecondaryColor", "Captions, hints and unselected items.") },
            { name: "accentColor", display: TranslationManager.translate("settings.themes.name.accentColor", "Links & Active Items"),
              about: TranslationManager.translate("settings.themes.about.accentColor", "Some links, the open home item, and the machine status while running.") },
            { name: "borderColor", display: TranslationManager.translate("settings.themes.color.borderColor", "Border"),
              about: TranslationManager.translate("settings.themes.about.borderColor", "Outlines and dividing lines.") },
            { name: "iconColor", display: TranslationManager.translate("settings.themes.name.iconColor", "Icons & Bottom Bar Text"),
              about: TranslationManager.translate("settings.themes.about.iconColor", "Bottom bar text and plain icons.") },
            { name: "bottomBarColor", display: TranslationManager.translate("settings.themes.color.bottomBarColor", "Bottom Bar"),
              about: TranslationManager.translate("settings.themes.about.bottomBarColor", "The bar along the bottom of each page.") }
        ]},
        { category: TranslationManager.translate("settings.themes.category.status", "Status"), colors: [
            { name: "successColor", display: TranslationManager.translate("settings.themes.color.successColor", "Success"),
              about: TranslationManager.translate("settings.themes.about.successColor", "Connected, ready and finished.") },
            { name: "warningColor", display: TranslationManager.translate("settings.themes.color.warningColor", "Warning"),
              about: TranslationManager.translate("settings.themes.about.warningColor", "Warnings and heating up.") },
            { name: "highlightColor", display: TranslationManager.translate("settings.themes.name.highlightColor", "Changed Values"),
              about: TranslationManager.translate("settings.themes.about.highlightColor", "A temperature, yield or dose you have overridden.") },
            { name: "errorColor", display: TranslationManager.translate("settings.themes.name.errorColor", "Errors & Stop Buttons"),
              about: TranslationManager.translate("settings.themes.about.errorColor", "Errors, STOP and delete buttons.") }
        ]},
        { category: TranslationManager.translate("settings.themes.category.chart", "Chart"),
          about: TranslationManager.translate("settings.themes.about.chart", "This line on graphs, and its readings elsewhere."), colors: [
            { name: "pressureColor", display: TranslationManager.translate("settings.themes.color.pressureColor", "Pressure") },
            { name: "pressureGoalColor", display: TranslationManager.translate("settings.themes.color.pressureGoalColor", "Pressure Goal") },
            { name: "flowColor", display: TranslationManager.translate("settings.themes.color.flowColor", "Flow") },
            { name: "flowGoalColor", display: TranslationManager.translate("settings.themes.color.flowGoalColor", "Flow Goal") },
            { name: "temperatureColor", display: TranslationManager.translate("settings.themes.color.temperatureColor", "Temperature") },
            { name: "temperatureGoalColor", display: TranslationManager.translate("settings.themes.color.temperatureGoalColor", "Temp Goal") },
            { name: "weightColor", display: TranslationManager.translate("settings.themes.color.weightColor", "Weight") },
            { name: "weightFlowColor", display: TranslationManager.translate("settings.themes.color.weightFlowColor", "Weight Flow") },
            { name: "resistanceColor", display: TranslationManager.translate("settings.themes.color.resistanceColor", "Resistance") },
            { name: "waterLevelColor", display: TranslationManager.translate("settings.themes.color.waterLevelColor", "Water Level"),
              about: TranslationManager.translate("settings.themes.about.waterLevelColor", "The water level on the home page.") }
        ].concat(BelkaPortal.owned ? [
            { name: "portalEcColor", display: TranslationManager.translate("settings.themes.color.portalEcColor", "PORTAL EC") },
            { name: "portalTemperatureColor", display: TranslationManager.translate("portal.outletTemperature", "PORTAL temperature") }
        ] : [])},
        { category: TranslationManager.translate("settings.themes.category.shotresults", "Shot Results"),
          about: TranslationManager.translate("settings.themes.about.shotresults", "This figure on the shot review and favorite details pages."), colors: [
            { name: "dyeDoseColor", display: TranslationManager.translate("settings.themes.color.dyeDoseColor", "Dose") },
            { name: "dyeOutputColor", display: TranslationManager.translate("settings.themes.color.dyeOutputColor", "Output") },
            { name: "dyeTdsColor", display: TranslationManager.translate("settings.themes.color.dyeTdsColor", "TDS") },
            { name: "dyeEyColor", display: TranslationManager.translate("settings.themes.color.dyeEyColor", "EY") }
        ]},
        { category: TranslationManager.translate("settings.themes.category.uiindicators", "UI Indicators"), colors: [
            { name: "buttonDisabled", display: TranslationManager.translate("settings.themes.name.buttonDisabled", "Disabled, Sleep & Quit"),
              about: TranslationManager.translate("settings.themes.about.buttonDisabled", "Buttons that are unavailable, plus Sleep and Quit.") },
            { name: "stopMarkerColor", display: TranslationManager.translate("settings.themes.color.stopMarkerColor", "Stop Marker"),
              about: TranslationManager.translate("settings.themes.about.stopMarkerColor", "The line on the live graph where the shot stopped.") },
            { name: "frameMarkerColor", display: TranslationManager.translate("settings.themes.color.frameMarkerColor", "Frame Marker"),
              about: TranslationManager.translate("settings.themes.about.frameMarkerColor", "The lines on shot graphs where each profile step starts.") },
            { name: "modifiedIndicatorColor", display: TranslationManager.translate("settings.themes.name.modifiedIndicatorColor", "Unsaved Changes"),
              about: TranslationManager.translate("settings.themes.about.modifiedIndicatorColor", "The \"Modified\" note in the profile editor.") },
            { name: "simulationIndicatorColor", display: TranslationManager.translate("settings.themes.name.simulationIndicatorColor", "Simulator Title"),
              about: TranslationManager.translate("settings.themes.about.simulationIndicatorColor", "The page title while the simulator is running.") },
            { name: "warningButtonColor", display: TranslationManager.translate("settings.themes.color.warningButtonColor", "Warning Button"),
              about: TranslationManager.translate("settings.themes.about.warningButtonColor", "Buttons to think twice about, such as Update All.") }
        ]},
        { category: TranslationManager.translate("settings.themes.category.listsbadges", "Lists & Badges"), colors: [
            { name: "rowAlternateColor", display: TranslationManager.translate("settings.themes.name.rowAlternateColor", "Import List Row 1"),
              about: TranslationManager.translate("settings.themes.about.rowAlternateColor", "Every other row in the profile import list.") },
            { name: "rowAlternateLightColor", display: TranslationManager.translate("settings.themes.name.rowAlternateLightColor", "Import List Row 2"),
              about: TranslationManager.translate("settings.themes.about.rowAlternateLightColor", "The rows in between in the profile import list.") },
            { name: "sourceBadgeBlueColor", display: TranslationManager.translate("settings.themes.name.sourceBadgeBlueColor", "Built-in Badge"),
              about: TranslationManager.translate("settings.themes.about.sourceBadgeBlueColor", "Profiles that come with the app.") },
            { name: "sourceBadgeGreenColor", display: TranslationManager.translate("settings.themes.name.sourceBadgeGreenColor", "Downloaded Badge"),
              about: TranslationManager.translate("settings.themes.about.sourceBadgeGreenColor", "Profiles you downloaded.") },
            { name: "sourceBadgeOrangeColor", display: TranslationManager.translate("settings.themes.name.sourceBadgeOrangeColor", "Custom Badge"),
              about: TranslationManager.translate("settings.themes.about.sourceBadgeOrangeColor", "Profiles you made, and custom widgets in the layout editor.") }
        ]}
    ]

    // Label and explanation of the colour being edited; `about` falls back to the category's.
    readonly property var selectedColorInfo: {
        for (const category of colorDefinitions) {
            const entry = category.colors.find(c => c.name === selectedColorName)
            if (entry)
                return { display: entry.display, about: entry.about || category.about || "" }
        }
        return { display: selectedColorName, about: "" }
    }

    // Bumped when the editing palette changes, to re-evaluate swatches
    property int _paletteVersion: 0

    function copyServicePalettes() {
        const remote = ThemeManagementService.palettes
        return { dark: Object.assign({}, remote.dark || {}),
                 light: Object.assign({}, remote.light || {}) }
    }

    function colorDraftValue(colorName) {
        const palette = paletteDrafts[editingPalette] || {}
        return palette[colorName] || ThemeManagementService.activeColors[colorName] || Theme[colorName] || "#ffffff"
    }

    function mergeDraftWithService(mode, colorName, colorValue, palettes) {
        const source = palettes || ThemeManagementService.palettes
        const drafts = Object.assign({}, paletteDrafts)
        const palette = Object.assign({}, paletteDrafts[mode] || {}, source[mode] || {})
        palette[colorName] = colorValue
        drafts[mode] = palette
        paletteDrafts = drafts
        hasPaletteDraft = true
        _paletteVersion++
    }

    function submitPaletteColor(mode, colorName, colorValue) {
        if (!ThemeManagementService.ready || paletteWriteRequestId.length > 0) {
            themeOperationFailed(TranslationManager.translate("common.settingsNotReady", "Settings are not connected yet."))
            return false
        }
        mergeDraftWithService(mode, colorName, colorValue)
        const requestId = ThemeManagementService.newRequestId()
        paletteWriteRequestId = requestId
        pendingPaletteMode = mode
        pendingPaletteColorName = colorName
        pendingPaletteColorValue = colorValue
        const returnedId = ThemeManagementService.setPaletteColor(mode, colorName, colorValue,
                                                                   ThemeManagementService.revision,
                                                                   requestId)
        if (returnedId !== requestId) {
            paletteWriteRequestId = ""
            themeOperationFailed(TranslationManager.translate("common.operationFailed", "Operation failed"))
            return false
        }
        return true
    }

    function replaceDraftsFromService(palettes) {
        const remote = palettes || ThemeManagementService.palettes
        paletteDrafts = { dark: Object.assign({}, remote.dark || {}),
                          light: Object.assign({}, remote.light || {}) }
        hasPaletteDraft = false
        if (lastServiceDarkMode !== ThemeManagementService.darkMode) {
            lastServiceDarkMode = ThemeManagementService.darkMode
            editingPalette = ThemeManagementService.darkMode ? "dark" : "light"
        }
        _paletteVersion++
        selectColor(selectedColorName)
    }

    function discardPaletteDraft() {
        if (paletteWriteRequestId.length > 0)
            return
        replaceDraftsFromService(ThemeManagementService.palettes)
        pendingPaletteMode = ""
        pendingPaletteColorName = ""
        pendingPaletteColorValue = ""
    }

    function getColorValue(colorName) {
        var _v = _paletteVersion  // binding dependency
        return colorDraftValue(colorName)
    }

    // Suppresses onColorChanged while a colour is set programmatically
    property bool _selecting: false

    function selectColor(colorName) {
        _selecting = true
        selectedColorName = colorName
        selectedColorValue = getColorValue(colorName)
        colorEditor.setColor(selectedColorValue)
        hexField.text = Theme.colorToHex(selectedColorValue)
        _selecting = false
    }

    // Breaks the hex field / colorEditor feedback loop
    property bool _updatingFromHex: false

    function applyColorChange(newColor) {
        const colorValue = Theme.colorToHex(newColor)
        submitPaletteColor(editingPalette, selectedColorName, colorValue)
    }

    function previewColorChange(newColor) {
        const colorValue = Theme.colorToHex(newColor)
        pendingPaletteMode = editingPalette
        pendingPaletteColorName = selectedColorName
        pendingPaletteColorValue = colorValue
        selectedColorValue = newColor
        mergeDraftWithService(editingPalette, selectedColorName, colorValue)
    }

    function retryPaletteDraft() {
        if (hasPaletteDraft && pendingPaletteColorName.length > 0)
            submitPaletteColor(pendingPaletteMode, pendingPaletteColorName, pendingPaletteColorValue)
    }

    readonly property string editorViewId: ThemeManagementService.newRequestId()

    // Handled by the parent
    signal openSaveThemeDialog()
    signal themeOperationFailed(string message)
    onVisibleChanged: ThemeManagementService.setEditorVisible(editorViewId, visible)
    Component.onDestruction: ThemeManagementService.setEditorVisible(editorViewId, false)

    Component.onCompleted: {
        ThemeManagementService.setEditorVisible(editorViewId, visible)
        paletteDrafts = copyServicePalettes()
        if (ThemeManagementService.ready)
            selectColor(selectedColorName)
    }

    // Palette selection and unfinished color edits remain local to this tab instance.
    Connections {
        target: ThemeManagementService
        function onStateChanged() {
            if (!themesTab.hasPaletteDraft && themesTab.paletteWriteRequestId.length === 0)
            {
                themesTab.paletteDrafts = themesTab.copyServicePalettes()
                themesTab.selectColor(themesTab.selectedColorName)
            }
            if (themesTab.lastServiceDarkMode !== ThemeManagementService.darkMode
                    && !themesTab.hasPaletteDraft && themesTab.paletteWriteRequestId.length === 0) {
                themesTab.lastServiceDarkMode = ThemeManagementService.darkMode
                themesTab.editingPalette = ThemeManagementService.darkMode ? "dark" : "light"
                themesTab.selectColor(themesTab.selectedColorName)
            }
            themesTab._paletteVersion++
        }
    }

    ThemeAdvancedDialog {
        id: advancedDialog
        busy: themesTab.themeOperationBusy
        selectedColorName: themesTab.selectedColorName
        onSettingRequested: function(operation, values, revision) {
            themesTab.executeThemeOperation(operation, "", revision, values)
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        SettingsCard {
            searchId: "themeTools"
            title: TranslationManager.translate("settings.themes.tools", "Theme tools")
            showHeader: false
            Layout.fillWidth: true
            AccessibleButton {
                accessibleName: TranslationManager.translate("settings.themes.advanced", "Advanced theme controls")
                text: accessibleName
                enabled: ThemeManagementService.ready && !themesTab.themeOperationBusy
                onClicked: advancedDialog.open()
            }
        }

        // Main editor area
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: Theme.spacingSmall
            spacing: Theme.spacingMedium

            // Left panel: colour list
            SettingsCard {
                searchId: "themeColors"
                title: TranslationManager.translate("settings.search.themeColorsTitle", "Theme Colors")
                description: TranslationManager.translate("settings.search.themeColorsDesc", "Customize app color palette")
                keywords: ["color", "theme", "palette", "customize", "dark", "light"]
                showHeader: false
                fillContent: true
                contentMargins: Theme.spacingMedium
                spacing: Theme.spacingSmall
                Layout.maximumWidth: Math.max(0, themesTab.width * 0.4)

                Text {
                    text: TranslationManager.translate("settings.themes.theme", "Theme:") + " " + ThemeManagementService.activeThemeName
                    color: Theme.textColor
                    font: Theme.subtitleFont
                }

                ScrollView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                    ScrollBar.vertical.policy: ScrollBar.AsNeeded
                    rightPadding: effectiveScrollBarWidth
                    contentWidth: availableWidth
                    clip: true

                    ColumnLayout {
                        width: parent.width
                        spacing: Theme.spacingSmall

                        Repeater {
                            SettingsSearch.title: TranslationManager.translate("settings.search.themeColorsTitle", "Theme Colors")
                            model: themesTab.colorDefinitions

                            ColumnLayout {
                                id: categorySection
                                required property var modelData
                                required property int index

                                Layout.fillWidth: true
                                spacing: Theme.scaled(4)

                                // Category header
                                Text {
                                    text: categorySection.modelData.category
                                    color: Theme.textSecondaryColor
                                    font: Theme.labelFont
                                    topPadding: categorySection.index > 0 ? Theme.spacingSmall : 0
                                }

                                // Color swatches in this category
                                Repeater {
                                    id: colorRepeater
                                    property var colorList: categorySection.modelData.colors
                                    model: colorList.length

                                    ColorSwatch {
                                        required property int index

                                        property var colorData: colorRepeater.colorList[index]
                                        Layout.fillWidth: true
                                        colorName: colorData.name
                                        displayName: colorData.display
                                        colorValue: themesTab.getColorValue(colorData.name)
                                        selected: themesTab.selectedColorName === colorData.name
                                        inUse: ThemeManagementService.currentPageColors.indexOf(colorData.name) >= 0
                                        onClicked: themesTab.selectColor(colorData.name)
                                    }
                                }
                            }
                        }
                    }
                }

            }

            // Right panel: colour editor
            SettingsCard {
                searchId: "saveTheme"
                title: TranslationManager.translate("settings.search.saveThemeTitle", "Save Theme")
                description: TranslationManager.translate("settings.search.saveThemeDesc", "Save current color scheme as named theme")
                keywords: ["save", "theme", "preset", "custom"]
                // Its header ("Edit: <colour>") scrolls with the editor, inside the Flickable.
                showHeader: false
                fillContent: true
                contentMargins: Theme.spacingMedium
                clip: true

                Flickable {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    contentHeight: rightColumn.height
                    flickableDirection: Flickable.VerticalFlick
                    boundsBehavior: Flickable.StopAtBounds

                    ColumnLayout {
                        id: rightColumn
                        width: parent.width
                        spacing: Theme.spacingSmall

                        Text {
                            text: TranslationManager.translate("settings.themes.edit", "Edit:") + " " + themesTab.selectedColorInfo.display
                            color: Theme.textColor
                            font: Theme.subtitleFont
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                        }

                        Text {
                            text: themesTab.selectedColorInfo.about
                            visible: text.length > 0
                            color: Theme.textSecondaryColor
                            font: Theme.captionFont
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                        }

                        // Hex color input row
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.spacingSmall

                            Rectangle {
                                Layout.preferredWidth: Theme.scaled(32)
                                Layout.preferredHeight: Theme.scaled(32)
                                radius: Theme.scaled(6)
                                color: themesTab.selectedColorValue
                                border.color: Theme.borderColor
                                border.width: 1
                            }

                            StyledTextField {
                                id: hexField
                                Layout.preferredWidth: Theme.scaled(120)
                                enabled: !themesTab.themeOperationBusy
                                accessibleName: TranslationManager.translate("settings.themes.hexColor.accessible", "Hex color value")
                                text: Theme.colorToHex(themesTab.selectedColorValue)
                                font.family: Theme.monoFontFamily
                                font.pixelSize: Theme.bodyFont.pixelSize
                                inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText

                                onTextEdited: {
                                    themesTab.clipboardPasteFallback = false
                                    themesTab.clipboardMessage = ""
                                    if (/^#?[0-9a-fA-F]{6}$/.test(text.trim()))
                                        themesTab.applyClipboardColor(text)
                                }
                            }

                            AccessibleButton {
                                id: copyBtn
                                text: themesTab.pendingClipboardOperation === "writeText"
                                    ? TranslationManager.translate("colorEditor.copying", "Copying…")
                                    : (themesTab.clipboardCopySucceeded
                                       ? TranslationManager.translate("colorEditor.copied", "Copied")
                                       : TranslationManager.translate("colorEditor.copy", "Copy"))
                                accessibleName: TranslationManager.translate("colorEditor.copyAccessible", "Copy color hex to clipboard")
                                implicitWidth: Theme.scaled(50)
                                enabled: !themesTab.themeOperationBusy
                                onClicked: themesTab.startClipboardOperation("writeText")
                                Timer {
                                    id: copyResetTimer
                                    interval: 1000
                                    onTriggered: themesTab.clipboardCopySucceeded = false
                                }
                            }

                            AccessibleButton {
                                SettingsSearch.title: TranslationManager.translate("settings.search.pasteColor", "Paste color")
                                text: themesTab.pendingClipboardOperation === "readText"
                                    ? TranslationManager.translate("colorEditor.readingClipboard", "Reading…")
                                    : (themesTab.clipboardPasteFallback
                                       ? TranslationManager.translate("colorEditor.pasteKeyboardHint", "Paste with keyboard")
                                       : TranslationManager.translate("colorEditor.paste", "Paste"))
                                accessibleName: themesTab.clipboardPasteFallback
                                    ? TranslationManager.translate("colorEditor.pasteKeyboardHint", "Paste with keyboard")
                                    : TranslationManager.translate("colorEditor.pasteAccessible", "Paste color hex from clipboard")
                                implicitWidth: Theme.scaled(themesTab.clipboardPasteFallback ? 112 : 50)
                                enabled: !themesTab.themeOperationBusy
                                onClicked: {
                                    if (themesTab.clipboardPasteFallback) {
                                        hexField.forceActiveFocus()
                                        hexField.selectAll()
                                    } else {
                                        themesTab.startClipboardOperation("readText")
                                    }
                                }
                            }
                        }

                        Text {
                            Layout.fillWidth: true
                            visible: themesTab.clipboardMessage.length > 0
                            text: themesTab.clipboardMessage
                            color: Theme.errorColor
                            wrapMode: Text.Wrap
                            Accessible.name: text
                        }

                        ColorEditor {
                            id: colorEditor
                            enabled: ThemeManagementService.ready
                                && themesTab.pendingThemeRequestId.length === 0
                                && themesTab.paletteWriteRequestId.length === 0
                                && themesTab.pendingClipboardRequestId.length === 0
                            SettingsSearch.title: TranslationManager.translate("settings.search.colorEditor", "Color picker")
                            Layout.fillWidth: true
                            Layout.preferredHeight: Theme.scaled(140)

                            // Set a tick after onCompleted so the initial setColor() is not an edit
                            property bool initialized: false

                            Component.onCompleted: {
                                setColor(themesTab.selectedColorValue)
                                Qt.callLater(function() { initialized = true })
                            }

                            onColorChanged: {
                                if (initialized && !themesTab._selecting) {
                                    themesTab.previewColorChange(colorEditor.color)
                                }
                                if (!themesTab._updatingFromHex && !themesTab._selecting) {
                                    hexField.text = Theme.colorToHex(colorEditor.color)
                                }
                            }
                            onColorCommitted: value => themesTab.applyColorChange(value)
                        }

                        AccessibleButton {
                            visible: themesTab.hasPaletteDraft && themesTab.paletteWriteRequestId.length === 0
                            enabled: ThemeManagementService.ready
                            Layout.fillWidth: true
                            text: TranslationManager.translate("settings.themes.retryColor", "Retry color change")
                            accessibleName: TranslationManager.translate("settings.themes.retryColor", "Retry color change")
                            onClicked: themesTab.retryPaletteDraft()
                        }

                        AccessibleButton {
                            visible: themesTab.hasPaletteDraft && themesTab.paletteWriteRequestId.length === 0
                            enabled: ThemeManagementService.ready
                            Layout.fillWidth: true
                            text: TranslationManager.translate("settings.themes.discardColor", "Discard unfinished color change")
                            accessibleName: TranslationManager.translate("settings.themes.discardColor", "Discard unfinished color change")
                            onClicked: themesTab.discardPaletteDraft()
                        }

                        // Preset themes
                        Flow {
                            Layout.fillWidth: true
                            spacing: Theme.spacingSmall

                            Repeater {
                                id: presetRepeater
                                SettingsSearch.title: TranslationManager.translate("settings.search.presetThemes", "Preset themes")
                                model: ThemeManagementService.presets

                                Rectangle {
                                    id: presetChip
                                    required property var modelData

                                    height: Theme.scaled(36)
                                    width: presetRow.width + (modelData.isBuiltIn ? 0 : deleteBtn.width + 4)
                                    color: modelData.primaryColor
                                    radius: Theme.buttonRadius
                                    border.color: ThemeManagementService.activeThemeName === modelData.name ? Theme.primaryContrastColor : "transparent"
                                    border.width: 2

                                    Accessible.role: Accessible.Button
                                    Accessible.name: ThemeManagementService.activeThemeName === modelData.name
                                        ? modelData.name + ", " + TranslationManager.translate("accessibility.selected", "selected")
                                        : modelData.name
                                    Accessible.focusable: true
                                    Accessible.onPressAction: applyThemeArea.clicked(null)

                                    MouseArea {
                                        id: applyThemeArea
                                        anchors.left: parent.left
                                        anchors.top: parent.top
                                        anchors.bottom: parent.bottom
                                        anchors.right: deleteBtn.visible ? deleteBtn.left : parent.right
                                        enabled: ThemeManagementService.ready && !themesTab.themeOperationBusy
                                        onClicked: themesTab.executeThemeOperation("apply", presetChip.modelData.name,
                                                                                   ThemeManagementService.revision)
                                    }

                                    Row {
                                        id: presetRow
                                        anchors.left: parent.left
                                        anchors.verticalCenter: parent.verticalCenter
                                        leftPadding: Theme.scaled(12)
                                        rightPadding: presetChip.modelData.isBuiltIn ? 12 : 4

                                        Text {
                                            text: presetChip.modelData.name
                                            color: Theme.textOnFill(presetChip.color)
                                            font: Theme.labelFont
                                            anchors.verticalCenter: parent.verticalCenter
                                            Accessible.ignored: true
                                        }
                                    }

                                    Rectangle {
                                        id: deleteBtn
                                        visible: !presetChip.modelData.isBuiltIn
                                        enabled: ThemeManagementService.ready && !themesTab.themeOperationBusy
                                        width: Theme.scaled(24)
                                        height: Theme.scaled(24)
                                        radius: Theme.scaled(12)
                                        color: deleteArea.pressed ? Qt.darker(parent.color, 1.3) : Qt.darker(parent.color, 1.15)
                                        anchors.right: parent.right
                                        anchors.rightMargin: Theme.scaled(6)
                                        anchors.verticalCenter: parent.verticalCenter

                                        Accessible.role: Accessible.Button
                                        Accessible.name: TranslationManager.translate("settings.themes.delete", "Delete theme") + " " + presetChip.modelData.name
                                        Accessible.focusable: true
                                        Accessible.onPressAction: deleteArea.clicked(null)

                                        Text {
                                            text: "x"
                                            color: Theme.textOnFill(presetChip.color)
                                            font.pixelSize: Theme.scaled(12)
                                            font.bold: true
                                            anchors.centerIn: parent
                                            Accessible.ignored: true
                                        }

                                        MouseArea {
                                            id: deleteArea
                                            anchors.fill: parent
                                            onClicked: {
                                                themesTab.executeThemeOperation("delete", presetChip.modelData.name,
                                                                                ThemeManagementService.revision)
                                            }
                                        }
                                    }
                                }
                            }

                            // Save current theme
                            Rectangle {
                                height: Theme.scaled(36)
                                width: saveText.width + 24
                                color: Theme.surfaceColor
                                radius: Theme.buttonRadius
                                border.color: Theme.borderColor
                                border.width: 1

                                Text {
                                    id: saveText
                                    text: "+ " + TranslationManager.translate("settings.themes.save", "Save")
                                    color: Theme.textColor
                                    font: Theme.labelFont
                                    anchors.centerIn: parent
                                    Accessible.ignored: true
                                }

                                AccessibleMouseArea {
                                    id: saveThemeArea
                                    anchors.fill: parent
                                    enabled: ThemeManagementService.ready && !themesTab.themeOperationBusy
                                    accessibleName: TranslationManager.translate("settings.themes.save", "Save") + " " + TranslationManager.translate("settings.themes.accessible.currenttheme", "current theme")
                                    SettingsSearch.title: TranslationManager.translate("settings.search.saveThemeTitle", "Save Theme")
                                    onAccessibleClicked: themesTab.openSaveThemeDialog()
                                }
                            }
                        }

                        AccessibleButton {
                            id: randomThemeBtn
                            Layout.fillWidth: true
                            enabled: ThemeManagementService.ready && !themesTab.themeOperationBusy
                            text: TranslationManager.translate("settings.themes.randomTheme", "Random Theme")
                            accessibleName: TranslationManager.translate("settings.themes.randomThemeAccessible", "Apply a random color theme")
                            onClicked: themesTab.executeThemeOperation("random", "",
                                                                       ThemeManagementService.revision)
                            background: Rectangle {
                                gradient: Gradient {
                                    orientation: Gradient.Horizontal
                                    GradientStop { position: 0.0; color: "#ff6b6b" }
                                    GradientStop { position: 0.25; color: "#ffd93d" }
                                    GradientStop { position: 0.5; color: "#6bcb77" }
                                    GradientStop { position: 0.75; color: "#4d96ff" }
                                    GradientStop { position: 1.0; color: "#9b59b6" }
                                }
                                radius: Theme.buttonRadius
                                opacity: randomThemeBtn.pressed ? 0.8 : 1.0
                            }
                            contentItem: Text {
                                text: randomThemeBtn.text
                                color: Theme.contrastColorFor("#6bcb77")
                                font.pixelSize: Theme.bodyFont.pixelSize
                                font.bold: true
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }
                        }
                    }
                }
            }
        }
    }

}
