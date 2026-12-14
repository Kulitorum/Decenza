pragma ComponentBehavior: Bound

import QtQuick
import Decenza
import "../ShotPlanConfig.js" as ShotPlanConfig

// Shows the steam plan instead while in steam context, unless the "Steam plan" option is off.
// Page/mode state comes from Theme: a separately-loaded widget cannot see the pageStack id.
LayoutWidgetItem {
    id: root

    // Resolution of `shotPlanItems` and the legacy shotPlanShow* booleans is shared with the editor.
    readonly property var itemOrder: ShotPlanConfig.itemsFor(modelData)
    readonly property bool sentence: modelData.shotPlanSentence !== false
    // Sentence mode only: the detail tail renders below the sentence. Bars ignore it.
    readonly property bool stacked: modelData.shotPlanStacked === true
    // Drops the "profileDefault →" arrow from the yield.
    readonly property bool yieldTargetOnly: modelData.shotPlanYieldTargetOnly === true
    readonly property bool showSteamPlan: modelData.shotPlanShowSteamPlan !== false

    // The ACTIVE STORE's yield/temp are the BASELINE, not overrides of the profile
    // (recipe-baseline-not-override, #1485), so a designed yield shows as "40.0g", not
    // "36.0 → 40.0g", and neither is tinted at the store's own values.
    //
    // The yield baseline is the whole recipe -> bag -> profile LADDER (add-yield-ratio-anchor),
    // passed unconditionally: a bean's own anchor is its design too, and Brew Settings'
    // Clear/Update gate on the same ladder.
    readonly property double _baselineYieldG: MainController.activeBaselineYieldG
    readonly property double _recipeBaselineTemp:
        (RecipeService.activeRecipeId >= 0
         && ProfileManager.profileTargetTemperature > 0
         && Math.abs(MainController.activeRecipeTempOffsetC || 0) > 0.05)
            ? ProfileManager.profileTargetTemperature + MainController.activeRecipeTempOffsetC : 0

    readonly property bool _steamContext: showSteamPlan && (
        Theme.currentOperationMode === "steam"
        || Theme.currentPageObjectName === "steamPage"
        || MachineState.phase === MachineState.Phase.Steaming)
    // Swap only when the steam plan has text: with the "Off" pitcher it is empty, and
    // swapping would blank the widget and leave a phantom focusable a11y node.
    readonly property bool _steamMode: _steamContext
        && (compactSteamPlan.text !== "" || fullSteamPlan.text !== "")

    implicitWidth: isCompact ? compactContent.implicitWidth : fullContent.implicitWidth
    implicitHeight: isCompact ? compactContent.implicitHeight : fullContent.implicitHeight

    readonly property string planAccessibleName: {
        if (root._steamMode) {
            let sp = compactSteamPlan.text || fullSteamPlan.text || ""
            return sp ? TranslationManager.translate("plan.a11y.steamPlan", "Steam plan: %1").arg(sp)
                      : TranslationManager.translate("plan.a11y.steamPlanEmpty", "Steam plan")
        }
        var plan = compactShotPlan.text || fullShotPlan.text || ""
        return plan ? TranslationManager.translate("plan.a11y.shotPlan", "Shot plan: %1. Tap to edit").arg(plan)
                    : TranslationManager.translate("plan.a11y.shotPlanEmpty", "Shot plan")
    }
    function openBrewSettings() {
        if (!root._steamMode) AppShell.brewSettingsRequested()
    }

    Accessible.ignored: true

    // Qt 6.12 emits no platform role-change event (qtdeclarative/src/quick/items/
    // qquickaccessibleattached.cpp:423-429). Wasm updates names by the current
    // role (qtbase/src/plugins/platforms/wasm/qwasmaccessibility.cpp:789-795,
    // 894-900), leaving an old button's aria-label behind after a role change.
    // So the semantic object is replaced instead.
    Loader {
        id: planSemantics
        objectName: "planSemantics"
        anchors.fill: parent
        sourceComponent: root._steamMode ? steamSemantics : brewSemantics

        Component {
            id: steamSemantics
            Item {
                Accessible.role: Accessible.StaticText
                Accessible.name: root.planAccessibleName
                Accessible.focusable: true
                activeFocusOnTab: true
            }
        }
        Component {
            id: brewSemantics
            Item {
                Accessible.role: Accessible.Button
                Accessible.name: root.planAccessibleName
                Accessible.focusable: true
                Accessible.onPressAction: root.openBrewSettings()
                activeFocusOnTab: true
                Keys.onReturnPressed: root.openBrewSettings()
                Keys.onEnterPressed: root.openBrewSettings()
                Keys.onSpacePressed: root.openBrewSettings()
            }
        }
    }

    // --- COMPACT MODE ---
    Item {
        id: compactContent
        visible: root.isCompact
        anchors.fill: parent
        implicitWidth: root._steamMode ? compactSteamPlan.implicitWidth : compactShotPlan.implicitWidth
        implicitHeight: root._steamMode ? compactSteamPlan.implicitHeight : compactShotPlan.implicitHeight

        ShotPlanText {
            id: compactShotPlan
            anchors.centerIn: parent
            width: Math.min(implicitWidth, parent.width)
            visible: !root._steamMode && text !== ""
            itemOrder: root.itemOrder
            sentence: root.sentence
            yieldTargetOnly: root.yieldTargetOnly
            baselineYieldG: root._baselineYieldG
            recipeBaselineTemp: root._recipeBaselineTemp
            maxLines: 1
            onClicked: root.openBrewSettings()
        }
        SteamPlanText {
            id: compactSteamPlan
            anchors.centerIn: parent
            visible: root._steamMode && text !== ""
        }
    }

    // --- FULL MODE ---
    Item {
        id: fullContent
        visible: !root.isCompact
        anchors.fill: parent
        implicitWidth: root._steamMode ? fullSteamPlan.implicitWidth : fullShotPlan.implicitWidth
        implicitHeight: root._steamMode ? fullSteamPlan.implicitHeight : fullShotPlan.implicitHeight

        ShotPlanText {
            id: fullShotPlan
            anchors.centerIn: parent
            width: Math.min(implicitWidth, parent.width)
            visible: !root._steamMode && text !== ""
            itemOrder: root.itemOrder
            sentence: root.sentence
            yieldTargetOnly: root.yieldTargetOnly
            baselineYieldG: root._baselineYieldG
            recipeBaselineTemp: root._recipeBaselineTemp
            stacked: root.stacked
            // Gated on sentence: a stale stacked flag must not widen fragment mode's budget.
            maxLines: root.stacked && root.sentence ? 3 : 2
            onClicked: root.openBrewSettings()
        }
        SteamPlanText {
            id: fullSteamPlan
            anchors.centerIn: parent
            visible: root._steamMode && text !== ""
        }
    }
}
