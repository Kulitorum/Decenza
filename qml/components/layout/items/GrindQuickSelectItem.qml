import QtQuick
import QtQuick.Layouts
import Decenza

// Layout widget: grinder dial-in quick-select (composable-brew-bar).
// Thin wrapper over the shared GrindField (replace-grind-inputs-with-picker):
// the label above a tappable pill showing the current dial-in, tapping opens
// the grind/RPM picker. All row generation, stepping and the picker itself
// live in GrindRowSource / GrindField / GrindPickerDialog — this file only
// binds them to the LIVE dial-in in RecipeContext and applies commits through
// the same host-backed preference path used by shared pages.
//
// This is one of the TWO surfaces whose grinder context IS the active grinder
// (Brew Settings is the other) — both edit the live dial-in. The record hosts
// inject the grinder that owns their value instead: the shot's in post-shot
// review, the recipe's package in the wizard.
LayoutWidgetItem {
    id: root
    readonly property string labelText:
        TranslationManager.translate("grind.quickSelect.label", "Grind")
    // requestId -> the revision it was sent against, for the #2253 refusal log.
    property var _pendingPreferenceRevisions: ({})

    function setGrindPreference(fields: var): void {
        if (!RecipeContext.ready) {
            WebDebugLogger.warn("Recipes", "GrindQuickSelectItem", "grind change refused: RecipeContext not ready")
            HomePresetActions.failed(TranslationManager.translate(
                "idle.operationFailed", "The selection could not be changed. Please try again."))
            return
        }
        const requestId = RecipeContext.newRequestId()
        const revision = RecipeContext.revision
        const pending = Object.assign({}, _pendingPreferenceRevisions)
        pending[requestId] = revision
        _pendingPreferenceRevisions = pending
        const values = { "dyeGrinderSetting": fields.grindSetting }
        if (Object.prototype.hasOwnProperty.call(fields, "rpm"))
            values.dyeGrinderRpm = fields.rpm
        RecipeContext.setPreference(requestId, "grindDialIn", values, revision)
    }

    function finishGrindPreference(requestId: string, name: string, success: bool, reason: string): void {
        if (name !== "grindDialIn" || !Object.prototype.hasOwnProperty.call(_pendingPreferenceRevisions, requestId))
            return
        const sentRevision = _pendingPreferenceRevisions[requestId]
        const pending = Object.assign({}, _pendingPreferenceRevisions)
        delete pending[requestId]
        _pendingPreferenceRevisions = pending
        if (!success) {
            WebDebugLogger.warn("Recipes", "GrindQuickSelectItem",
                ["grind change refused:", reason, "- sent revision", sentRevision,
                 "now", RecipeContext.revision].map(String).join(" "))
            HomePresetActions.failed(TranslationManager.translate(
                "idle.operationFailed", "The selection could not be changed. Please try again."))
        }
    }

    Connections {
        target: RecipeContext
        function onPreferenceCompleted(requestId, name, success, preferences, reason) {
            root.finishGrindPreference(requestId, name, success, reason)
        }
    }

    implicitWidth: col.implicitWidth
    implicitHeight: col.implicitHeight

    ColumnLayout {
        id: col
        anchors.centerIn: parent
        width: parent.width
        spacing: Theme.scaled(2)

        Text {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            text: root.labelText
            color: root.zoneTextColor
            font: Theme.labelFont
        }

        GrindField {
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: implicitWidth
            Layout.preferredHeight: implicitHeight
            presentation: "pill"
            zoneTextColor: root.zoneTextColor
            zoneStyle: root.zoneStyle
            zoneFillOverride: root.zoneFillOverride
            grinderBrand: String(RecipeContext.preferences.dyeGrinderBrand || "")
            grinderModel: String(RecipeContext.preferences.dyeGrinderModel || "")
            grindSetting: String(RecipeContext.preferences.dyeGrinderSetting || "")
            rpmValue: RecipeContext.preferences.dyeGrinderRpm > 0
                ? RecipeContext.preferences.dyeGrinderRpm : 0

            // RecipeContext's host setter delegates to SettingsDye, which keeps
            // the active package's last-used dial-in current.
            //
            // Explicit clears apply here too: emptying the field and pressing
            // Done is deliberate. Every host applies clears.
            onDialInCommitted: function(fields) { root.setGrindPreference(fields) }
        }
    }
}
