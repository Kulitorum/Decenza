// Bound lets the delegate resolve `autoFavoritesPage` and `favoritesListView` statically.
// It declares `model` required: without it Bound stops role injection and every card
// renders blank at runtime, silently.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import QtQuick.Layouts
import QtQuick.Effects
import Decenza
import "../components/BagName.js" as BagName

T.Page {
    id: autoFavoritesPage
    readonly property string pageTitle: TranslationManager.translate("autofavorites.title", "Auto-Favorites")

    objectName: "autoFavoritesPage"
    background: ThemedPageBackground {}

    function openSettings() { settingsPopup.open() }

    property string _loadRequest: ""
    property string _favoritesRequest: ""
    readonly property bool _waitingForShotLoad: _loadRequest.length > 0
    readonly property var preferences: HistoryService.preferences

    StatusToast { id: actionError; error: true }
    PreferenceWrite {
        id: preferenceWrite
        historyPreferences: true
        onFailed: message => actionError.show(message)
    }

    Component.onCompleted: loadFavorites()
    StackView.onActivated: loadFavorites()

    function loadFavorites() {
        if (!HistoryService.ready) return
        _favoritesRequest = HistoryService.requestAutoFavorites(
            preferences.autoFavoritesGroupBy || "bean_profile",
            preferences.autoFavoritesMaxItems || 10)
    }

    Connections {
        target: HistoryService
        function onStateChanged() { if (HistoryService.ready) autoFavoritesPage.loadFavorites() }
        function onPreferencesChanged() { autoFavoritesPage.loadFavorites() }
        function onHistoryDataChanged() { if (autoFavoritesPage.visible) autoFavoritesPage.loadFavorites() }
        function onOperationCompleted(requestId, operation, success, result, reason) {
            if (requestId === autoFavoritesPage._loadRequest) {
                autoFavoritesPage._loadRequest = ""
                if (success) {
                    AppShell.pendingBrewDialog = !!autoFavoritesPage.preferences.autoFavoritesOpenBrewSettings
                    AppShell.backRequested()
                } else actionError.show(TranslationManager.translate(
                    "shothistory.loadShotRefused", "Could not load this shot. Its profile may not be installed."))
            } else if (requestId === autoFavoritesPage._favoritesRequest) {
                autoFavoritesPage._favoritesRequest = ""
                favoritesModel.clear()
                if (!success) {
                    actionError.show(TranslationManager.translate(
                        "shothistory.loadFailed", "Could not load shot history"))
                    return
                }
                const rows = result.favorites || []
                for (let i = 0; i < rows.length; ++i) {
                    if (autoFavoritesPage.preferences.autoFavoritesHideUnrated && rows[i].avgEnjoyment <= 0) continue
                    favoritesModel.append(rows[i])
                }
            }
        }
    }

    // Takes the mode as an argument: a binding records no dependency on a property a
    // called function reads, so `groupByIncludes` would never re-evaluate on a mode change.
    function includesFor(groupBy) {
        var hasGrindSetting = (groupBy === "bean_profile_grinder" || groupBy === "bean_profile_grinder_weight")
        var hasEquipment = (groupBy === "bean_profile" || hasGrindSetting)
        return {
            bean: (groupBy === "bean" || hasEquipment),
            profile: (groupBy === "profile" || hasEquipment),
            // Package and grind setting are separate keys: the default mode groups by
            // package across every grind setting.
            equipment: hasEquipment,
            grindSetting: hasGrindSetting
        }
    }

    readonly property var groupByIncludes: autoFavoritesPage.includesFor(autoFavoritesPage.preferences.autoFavoritesGroupBy)


    // targetWeight is the selected shot's yield_override; legacy shots without one read 0.
    // Approximates what applyLoadedShotMetadata applies on Load, which falls back to
    // finalWeight only when the profile's targetWeight is also 0 (sub-gram, legacy rows only).
    function favoriteYield(targetWeight, finalWeight) {
        return targetWeight > 0 ? targetWeight : (finalWeight || 0)
    }

    function buildGroupByText(beanBrand, beanType, profileName, equipmentName, grinderBrand, grinderModel, grinderSetting, doseWeight, targetWeight, finalWeight, shotCount, avgEnjoyment) {
        var includes = autoFavoritesPage.groupByIncludes
        var parts = []

        var includeBean = includes.bean
        var includeProfile = includes.profile

        if (includeBean) {
            let bean = BagName.shotFullName({ beanBrand: beanBrand, beanType: beanType })
            if (bean) parts.push(bean)
        }
        if (includeProfile && profileName)
            parts.push(profileName)
        if (includes.equipment) {
            // Same text as the card. The grind setting is named only in the modes
            // that key on it; the default mode spans every setting.
            let pkg = equipmentName
                || ((grinderBrand || "") + " " + (grinderModel || "")).trim()
            if (includes.grindSetting && grinderSetting)
                pkg = (pkg + " @ " + grinderSetting).trim()
            if (pkg) parts.push(pkg)
        }

        parts.push((doseWeight || 0).toFixed(1) + "g to " + favoriteYield(targetWeight, finalWeight).toFixed(1) + "g")
        parts.push(shotCount + " " + TranslationManager.translate("autofavorites.shots", "shots"))
        if (avgEnjoyment > 0)
            parts.push(avgEnjoyment + "% enjoyment")

        return parts.join(". ")
    }

    ListModel {
        id: favoritesModel
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.standardMargin
        anchors.topMargin: Theme.pageTopMargin
        anchors.bottomMargin: Theme.bottomBarHeight + Theme.spacingMedium
        spacing: Theme.spacingMedium

        // Header
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingMedium

            Text {
                text: favoritesModel.count + " " +
                      TranslationManager.translate("autofavorites.combinations", "combinations")
                font.family: Theme.labelFont.family
                font.pixelSize: Theme.labelFont.pixelSize
                color: Theme.textSecondaryColor
            }

            Item { Layout.fillWidth: true }

            Rectangle {
                id: settingsButton
                Layout.preferredWidth: Theme.scaled(36)
                Layout.preferredHeight: Theme.scaled(36)
                radius: Theme.scaled(18)
                color: Theme.cardBackgroundColor
                Accessible.ignored: true

                Image {
                    anchors.centerIn: parent
                    source: "qrc:/icons/settings.svg"
                    sourceSize.width: Theme.scaled(20)
                    sourceSize.height: Theme.scaled(20)
                    Accessible.ignored: true

                    layer.enabled: true
                    layer.smooth: true
                    layer.effect: MultiEffect {
                        colorization: 1.0
                        colorizationColor: Theme.textSecondaryColor
                    }
                }

                AccessibleMouseArea {
                    anchors.fill: parent
                    accessibleName: TranslationManager.translate("autofavorites.settings", "Auto-Favorites Settings")
                    accessibleItem: settingsButton
                    onAccessibleClicked: settingsPopup.open()
                }
            }
        }

        ListView {
            id: favoritesListView
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: Theme.spacingSmall
            model: favoritesModel

            delegate: Rectangle {
                id: favoriteDelegate
                required property var model

                width: favoritesListView.width
                height: contentColumn.implicitHeight + Theme.spacingMedium * 2
                radius: Theme.cardRadius
                color: Theme.cardBackgroundColor
                Accessible.ignored: true

                property string _beanText: BagName.shotFullName(favoriteDelegate.model)
                property bool _hasBean: !!(favoriteDelegate.model.beanBrand || favoriteDelegate.model.beanType)
                property bool _hasProfile: !!(favoriteDelegate.model.profileName && favoriteDelegate.model.profileName.length > 0)
                // A group label requires one matching recipe across the group.
                property bool _hasRecipe: (favoriteDelegate.model.recipeId || 0) > 0
                    && !!favoriteDelegate.model.recipeName
                property bool _recipeArchived: _hasRecipe && (favoriteDelegate.model.recipeArchived === true)
                property string _equipmentText: favoriteDelegate.model.equipmentName
                    || ((favoriteDelegate.model.grinderBrand || "") + " " + (favoriteDelegate.model.grinderModel || "")).trim()
                // A recipe already names its equipment.
                property bool _hasEquipment: !favoriteDelegate._hasRecipe
                    && autoFavoritesPage.groupByIncludes.equipment
                    && favoriteDelegate._equipmentText !== ""
                // The card shows the archived state only by dimming, so speak it.
                property string _recipeSpoken: !_hasRecipe ? ""
                    : (_recipeArchived
                       ? TranslationManager.translate("autofavorites.accessible.recipeArchived",
                                                      "%1 (archived recipe)").arg(favoriteDelegate.model.recipeName)
                       : favoriteDelegate.model.recipeName) + ". "
                property string _groupByText: _recipeSpoken + autoFavoritesPage.buildGroupByText(
                    favoriteDelegate.model.beanBrand, favoriteDelegate.model.beanType, favoriteDelegate.model.profileName,
                    favoriteDelegate.model.equipmentName,
                    favoriteDelegate.model.grinderBrand, favoriteDelegate.model.grinderModel, favoriteDelegate.model.grinderSetting,
                    favoriteDelegate.model.doseWeightG, favoriteDelegate.model.targetWeightG, favoriteDelegate.model.finalWeightG,
                    favoriteDelegate.model.shotCount, favoriteDelegate.model.avgEnjoyment)

                AccessibleMouseArea {
                    anchors.fill: parent
                    accessibleName: favoriteDelegate._groupByText
                    accessibleItem: favoriteDelegate
                    onAccessibleClicked: {} // Informational only
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.margins: Theme.spacingMedium
                    spacing: Theme.spacingMedium

                    ColumnLayout {
                        id: contentColumn
                        Layout.fillWidth: true
                        spacing: Theme.scaled(4)

                        // Same three lines as a Shot History row. The identity keeps its
                        // own line: in a Flow the separator is a sibling item, left behind
                        // as a dangling middot when the bean wraps.
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.spacingSmall

                            ThemedIcon {
                                visible: favoriteDelegate._hasRecipe
                                source: DrinkType.icon(favoriteDelegate.model.recipeDrinkType || "")
                                iconSize: Theme.subtitleFont.pixelSize
                                color: favoriteDelegate._recipeArchived ? Theme.textSecondaryColor
                                                                        : Theme.primaryTextColor
                                Accessible.ignored: true
                            }

                            Text {
                                text: favoriteDelegate._hasRecipe ? (favoriteDelegate.model.recipeName || "")
                                                                  : (favoriteDelegate.model.profileName || "")
                                font: Theme.subtitleFont
                                color: favoriteDelegate._recipeArchived ? Theme.textSecondaryColor
                                                                        : Theme.primaryTextColor
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                visible: text !== ""
                                Accessible.ignored: true
                            }
                        }

                        // Whatever the identity line did not carry
                        Text {
                            text: {
                                var parts = []
                                if (favoriteDelegate._hasRecipe && favoriteDelegate._hasProfile)
                                    parts.push(favoriteDelegate.model.profileName)
                                if (favoriteDelegate._hasBean) parts.push(favoriteDelegate._beanText)
                                if (favoriteDelegate._hasEquipment) parts.push(favoriteDelegate._equipmentText)
                                return parts.join("  \u00b7  ")
                            }
                            font: Theme.labelFont
                            color: Theme.textSecondaryColor
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            visible: text !== ""
                            Accessible.ignored: true
                        }

                        RowLayout {
                            spacing: Theme.spacingLarge

                            Text {
                                text: (favoriteDelegate.model.doseWeightG || 0).toFixed(1) + "g \u2192 " +
                                      autoFavoritesPage.favoriteYield(favoriteDelegate.model.targetWeightG, favoriteDelegate.model.finalWeightG).toFixed(1) + "g"
                                font: Theme.labelFont
                                color: Theme.textSecondaryColor
                                Accessible.ignored: true
                            }

                            Text {
                                text: favoriteDelegate.model.shotCount + " " +
                                      TranslationManager.translate("autofavorites.shots", "shots")
                                font: Theme.labelFont
                                color: Theme.textSecondaryColor
                                Accessible.ignored: true
                            }

                            Text {
                                text: favoriteDelegate.model.avgEnjoyment > 0 ? favoriteDelegate.model.avgEnjoyment + "%" : ""
                                font: Theme.labelFont
                                color: Theme.warningColor
                                visible: favoriteDelegate.model.avgEnjoyment > 0
                                Accessible.ignored: true
                            }
                        }
                    }

                    Rectangle {
                        id: infoButton
                        Layout.preferredWidth: Theme.scaled(70)
                        Layout.preferredHeight: Theme.scaled(40)
                        radius: Theme.scaled(20)
                        color: Theme.primaryColor
                        Accessible.ignored: true

                        Text {
                            anchors.centerIn: parent
                            text: TranslationManager.translate("autofavorites.info", "Info")
                            font.pixelSize: Theme.scaled(14)
                            font.bold: true
                            color: Theme.primaryContentColor
                            Accessible.ignored: true
                        }

                        AccessibleMouseArea {
                            anchors.fill: parent
                            accessibleName: TranslationManager.translate("autofavorites.favoriteInfo", "Favorite info") +
                                ". " + favoriteDelegate._groupByText
                            accessibleItem: infoButton
                            onAccessibleClicked: {
                                // Use the group dose bucket so the Info
                                // page's averages cover the shots the card aggregates.
                                AppShell.autoFavoriteInfoRequested({
                                    shotId: favoriteDelegate.model.shotId,
                                    groupBy: autoFavoritesPage.preferences.autoFavoritesGroupBy,
                                    beanBrand: favoriteDelegate.model.beanBrand || "",
                                    beanType: favoriteDelegate.model.beanType || "",
                                    profileName: favoriteDelegate.model.profileName || "",
                                    grinderBrand: favoriteDelegate.model.grinderBrand || "",
                                    grinderModel: favoriteDelegate.model.grinderModel || "",
                                    equipmentName: favoriteDelegate.model.equipmentName || "",
                                    equipmentId: favoriteDelegate.model.equipmentId ?? 0,
                                    grinderSetting: favoriteDelegate.model.grinderSetting || "",
                                    doseBucket: favoriteDelegate.model.doseBucket || 0,
                                    targetWeight: favoriteDelegate.model.targetWeightG || 0,
                                    avgEnjoyment: favoriteDelegate.model.avgEnjoyment || 0,
                                    shotCount: favoriteDelegate.model.shotCount || 0
                                })
                            }
                        }
                    }

                    Rectangle {
                        id: showButton
                        Layout.preferredWidth: Theme.scaled(70)
                        Layout.preferredHeight: Theme.scaled(40)
                        radius: Theme.scaled(20)
                        color: Theme.primaryColor
                        Accessible.ignored: true

                        Text {
                            anchors.centerIn: parent
                            text: TranslationManager.translate("autofavorites.show", "Show")
                            font.pixelSize: Theme.scaled(14)
                            font.bold: true
                            color: Theme.primaryContentColor
                            Accessible.ignored: true
                        }

                        AccessibleMouseArea {
                            anchors.fill: parent
                            accessibleName: TranslationManager.translate("autofavorites.showShots", "Show shots") +
                                ". " + favoriteDelegate._groupByText
                            accessibleItem: showButton
                            onAccessibleClicked: {
                                var includes = autoFavoritesPage.groupByIncludes
                                var filter = {}

                                if (includes.bean) {
                                    if (favoriteDelegate.model.beanBrand) filter.beanBrand = favoriteDelegate.model.beanBrand
                                    if (favoriteDelegate.model.beanType) filter.beanType = favoriteDelegate.model.beanType
                                }
                                if (includes.profile && favoriteDelegate.model.profileName)
                                    filter.profileName = favoriteDelegate.model.profileName
                                if (includes.equipment) {
                                    // The package id, not brand and model: two baskets on one
                                    // grinder are two cards. Always present: requestAutoFavorites
                                    // sets it over COALESCE(equipment_id, 0).
                                    filter.equipmentId = favoriteDelegate.model.equipmentId
                                    // Banner-only, for the "Filtered:" line.
                                    filter.equipmentLabel = favoriteDelegate._equipmentText
                                }
                                if (includes.grindSetting && favoriteDelegate.model.grinderSetting)
                                    filter.grinderSetting = favoriteDelegate.model.grinderSetting
                                // Weight mode groups on a 0.5 g dose bucket and an exact target
                                // yield; mirror both so "Show" scopes to the card's shots.
                                if (autoFavoritesPage.preferences.autoFavoritesGroupBy === "bean_profile_grinder_weight") {
                                    let bucket = favoriteDelegate.model.doseBucket || 0
                                    if (bucket > 0) {
                                        filter.minDose = bucket - 0.25
                                        filter.maxDose = bucket + 0.25
                                    }
                                    // The saved target (yield_override), not minYield/maxYield:
                                    // those filter the actual pour weight.
                                    let t = favoriteDelegate.model.targetWeightG || 0
                                    if (t > 0)
                                        filter.targetWeight = t
                                }

                                var props = {}
                                if (Object.keys(filter).length > 0)
                                    props.initialFilter = filter
                                AppShell.shotHistoryRequested(props)
                            }
                        }
                    }

                    Rectangle {
                        id: loadButton
                        enabled: HistoryService.ready && !autoFavoritesPage._waitingForShotLoad
                        Layout.preferredWidth: Math.max(Theme.scaled(104), loadLabel.implicitWidth + Theme.spacingMedium * 2)
                        Layout.preferredHeight: Theme.scaled(40)
                        radius: Theme.scaled(20)
                        color: Theme.primaryColor
                        Accessible.ignored: true

                        Text {
                            id: loadLabel
                            anchors.centerIn: parent
                            text: favoriteDelegate.model.isBest
                                ? TranslationManager.translate("autofavorites.loadBest", "Load best")
                                : TranslationManager.translate("autofavorites.loadLatest", "Load latest")
                            font.pixelSize: Theme.scaled(14)
                            font.bold: true
                            color: Theme.primaryContentColor
                            Accessible.ignored: true
                        }

                        AccessibleMouseArea {
                            anchors.fill: parent
                            accessibleName: loadLabel.text + ". " + favoriteDelegate._groupByText
                            accessibleItem: loadButton
                            onAccessibleClicked: {
                                if (!HistoryService.ready || autoFavoritesPage._waitingForShotLoad) return
                                autoFavoritesPage._loadRequest = HistoryService.loadShotWithMetadata(favoriteDelegate.model.shotId)
                            }
                        }
                    }

                    // Hidden when the group's shot already came from a recipe, as on
                    // Shot Detail (shot-pages-card-cleanup, history-recipe-identity).
                    Rectangle {
                        id: favRecipeButton
                        // Name-aware: a dangling recipe_id (row gone after a transfer or
                        // partial restore) still offers to create one.
                        visible: !favoriteDelegate._hasRecipe && !favoriteDelegate.model.shotHasRecipe
                        Layout.preferredWidth: Theme.scaled(70)
                        Layout.preferredHeight: Theme.scaled(40)
                        radius: Theme.scaled(20)
                        color: Theme.primaryColor
                        Accessible.ignored: true

                        Text {
                            anchors.centerIn: parent
                            text: TranslationManager.translate("autofavorites.recipe", "Recipe")
                            font.pixelSize: Theme.scaled(14)
                            font.bold: true
                            color: Theme.primaryContentColor
                            Accessible.ignored: true
                        }

                        AccessibleMouseArea {
                            anchors.fill: parent
                            accessibleName: TranslationManager.translate("autofavorites.accessible.recipe", "Create recipe from this favorite") +
                                ". " + favoriteDelegate._groupByText
                            accessibleItem: favRecipeButton
                            onAccessibleClicked: {
                                AppShell.recipeWizardRequested("create", { promoteShotId: favoriteDelegate.model.shotId })
                            }
                        }
                    }
                }
            }

            // Empty state
            Text {
                anchors.centerIn: parent
                text: TranslationManager.translate("autofavorites.empty",
                      "No shots yet. Make some espresso to build your favorites!")
                font.family: Theme.bodyFont.family
                font.pixelSize: Theme.bodyFont.pixelSize
                color: Theme.textSecondaryColor
                visible: favoritesModel.count === 0
                wrapMode: Text.Wrap
                width: parent.width - Theme.scaled(40)
                horizontalAlignment: Text.AlignHCenter
            }
        }
    }

    DecenzaDialog {
        id: settingsPopup
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width * 0.85, Theme.scaled(320))
        modal: true
        padding: Theme.scaled(20)
        title: TranslationManager.translate("autofavorites.settings", "Auto-Favorites Settings")
        header: Item {} // Our own header is in contentItem

        onOpened: {
            if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled) {
                AccessibilityManager.announce(TranslationManager.translate("autofavorites.settings", "Auto-Favorites Settings"))
            }
        }

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.color: Theme.borderColor
            border.width: 1
        }

        contentItem: ColumnLayout {
            spacing: Theme.spacingMedium

            Text {
                text: TranslationManager.translate("autofavorites.settings", "Auto-Favorites Settings")
                font.family: Theme.subtitleFont.family
                font.pixelSize: Theme.subtitleFont.pixelSize
                color: Theme.textColor
                Accessible.ignored: true
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(4)

                Text {
                    text: TranslationManager.translate("autofavorites.groupby", "Group by")
                    font.family: Theme.labelFont.family
                    font.pixelSize: Theme.labelFont.pixelSize
                    color: Theme.textSecondaryColor
                    Accessible.ignored: true
                }

                StyledComboBox {
                    enabled: preferenceWrite.ready
                    id: groupByCombo
                    SettingsSearch.route: "autoFavorites"
                    SettingsSearch.title: TranslationManager.translate("settings.search.autoFavoritesGrouping", "Auto-Favorites grouping")
                    SettingsSearch.keywords: ["auto favorites", "group", "history"]
                    Layout.fillWidth: true
                    accessibleLabel: TranslationManager.translate("autofavorites.groupby", "Group by")
                    model: [
                        TranslationManager.translate("autofavorites.groupby.bean", "Bean only"),
                        TranslationManager.translate("autofavorites.groupby.profile", "Profile only"),
                        // New keys, deliberately: the meaning changed, and a reworded
                        // fallback keeps its old translation (TranslationManager::noteSourceString).
                        TranslationManager.translate("autofavorites.groupby.beanprofileequipment", "Bean + Profile + Equipment"),
                        TranslationManager.translate("autofavorites.groupby.equipmentgrind", "Bean + Profile + Grind setting"),
                        TranslationManager.translate("autofavorites.groupby.equipmentgrindweight", "Bean + Profile + Grind setting + Weight")
                    ]
                    currentIndex: {
                        switch(autoFavoritesPage.preferences.autoFavoritesGroupBy) {
                            case "bean": return 0
                            case "profile": return 1
                            case "bean_profile_grinder": return 3
                            case "bean_profile_grinder_weight": return 4
                            default: return 2  // bean_profile
                        }
                    }
                    onActivated: {
                        var values = ["bean", "profile", "bean_profile", "bean_profile_grinder", "bean_profile_grinder_weight"]
                        preferenceWrite.submit("autoFavoritesGroupBy", values[currentIndex])
                        if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled) {
                            AccessibilityManager.announce(
                                TranslationManager.translate("autofavorites.groupby", "Group by") +
                                " " + displayText)
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingMedium

                Text {
                    text: TranslationManager.translate("autofavorites.maxitems", "Max items")
                    font.family: Theme.labelFont.family
                    font.pixelSize: Theme.labelFont.pixelSize
                    color: Theme.textSecondaryColor
                    Accessible.ignored: true
                }

                ValueInput {
                    enabled: preferenceWrite.connected
                    saving: preferenceWrite.busy
                    SettingsSearch.route: "autoFavorites"
                    SettingsSearch.title: TranslationManager.translate("settings.search.autoFavoritesMax", "Auto-Favorites maximum items")
                    SettingsSearch.keywords: ["auto favorites", "maximum", "count"]
                    // HistoryService clears its snapshot while disconnected; the fallback
                    // is display-only and never written without user input.
                    value: preferenceWrite.displayedValue(
                        "autoFavoritesMaxItems",
                        autoFavoritesPage.preferences.autoFavoritesMaxItems ?? 10)
                    from: 5
                    to: 50
                    stepSize: 5
                    accessibleName: TranslationManager.translate("autofavorites.maxitems", "Max items") +
                        ", " + effectiveValue
                    onValueCommitted: function(newValue) {
                        preferenceWrite.submit("autoFavoritesMaxItems", newValue)
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingMedium

                Text {
                    text: TranslationManager.translate("autofavorites.hideUnrated", "Hide unrated favorites")
                    font.family: Theme.labelFont.family
                    font.pixelSize: Theme.labelFont.pixelSize
                    color: Theme.textSecondaryColor
                    Layout.fillWidth: true
                    Accessible.ignored: true
                }

                StyledSwitch {
                    enabled: preferenceWrite.ready
                    SettingsSearch.route: "autoFavorites"
                    SettingsSearch.title: TranslationManager.translate("autofavorites.hideUnrated", "Hide unrated favorites")
                    SettingsSearch.keywords: ["auto favorites", "unrated", "history"]
                    checked: preferenceWrite.displayedValue(
                        "autoFavoritesHideUnrated",
                        autoFavoritesPage.preferences.autoFavoritesHideUnrated ?? false)
                    accessibleName: TranslationManager.translate("autofavorites.hideUnrated", "Hide unrated favorites")
                    onToggled: {
                        preferenceWrite.submit("autoFavoritesHideUnrated", checked)
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingMedium

                Text {
                    text: TranslationManager.translate("autofavorites.openBrewSettings", "Open brew settings after load")
                    font.family: Theme.labelFont.family
                    font.pixelSize: Theme.labelFont.pixelSize
                    color: Theme.textSecondaryColor
                    Layout.fillWidth: true
                    Accessible.ignored: true
                }

                StyledSwitch {
                    enabled: preferenceWrite.ready
                    SettingsSearch.route: "autoFavorites"
                    SettingsSearch.title: TranslationManager.translate("autofavorites.openBrewSettings", "Open brew settings after load")
                    SettingsSearch.keywords: ["auto favorites", "brew", "load"]
                    checked: preferenceWrite.displayedValue(
                        "autoFavoritesOpenBrewSettings",
                        autoFavoritesPage.preferences.autoFavoritesOpenBrewSettings ?? false)
                    accessibleName: TranslationManager.translate("autofavorites.openBrewSettings", "Open brew settings after load")
                    onToggled: preferenceWrite.submit("autoFavoritesOpenBrewSettings", checked)
                }
            }

            AccessibleButton {
                Layout.fillWidth: true
                text: TranslationManager.translate("common.close", "Close")
                accessibleName: TranslationManager.translate("common.close", "Close") + " " +
                    TranslationManager.translate("autofavorites.settings", "Auto-Favorites Settings")
                onClicked: settingsPopup.close()
            }
        }
    }

    BottomBar {
        title: TranslationManager.translate("autofavorites.title", "Auto-Favorites")
        onBackClicked: AppShell.backRequested()
    }
}
