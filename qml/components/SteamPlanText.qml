import QtQuick
import Decenza

// Steam analogue of ShotPlanText. No temperature: the only steam temperature is the
// boiler setpoint, not a milk target.
Item {
    id: root

    // getSteamPitcherPreset() is Q_INVOKABLE, so the binding also reads steamPitcherPresets to
    // re-run when the selected pitcher is edited without the index changing.
    readonly property var _preset: {
        void(SteamService.state.steamPitcherPresets)
        return SteamService.getSteamPitcherPreset(SteamService.state.selectedSteamPitcher)
    }
    readonly property bool _presetOff: !!(_preset && _preset.disabled)
    readonly property string _pitcherName: (_preset && _preset.name) ? String(_preset.name) : ""

    // The milk captured this session, else the last steam's.
    readonly property real _targetMilk:
        !SteamService.ready ? 0
            : PreparationService.state.sessionMeasuredMilkG > 0
                ? PreparationService.state.sessionMeasuredMilkG : (SteamService.state.lastSteamMilkG || 0)
    // Preparation owns the time: only captured milk scales it, never the last steam's.
    readonly property int _duration:
        SteamService.ready ? SteamService.state.plannedSteamDurationSec : 0

    readonly property string _milkStr: _targetMilk > 0 ? (_targetMilk.toFixed(0) + "g") : ""
    readonly property string _durStr: _duration > 0 ? (_duration + "s") : ""

    // Breaks "%N" in a user value (a pitcher named "50% off") so QString.arg can't substitute into it.
    function _argSafe(v) { return String(v).replace(/%(\d)/g, "%\u200B$1") }

    // One renderer for both `text` and `_rich`, so they can't drift. Disabled preset ⇒ "" ⇒ hidden.
    function _build(fmt, sep) {
        var _ = TranslationManager.translationVersion
        if (_presetOff) return ""
        if (_milkStr !== "" && _pitcherName !== "" && _durStr !== "") {
            // Users name presets "Large Pitcher"; avoid "…Large Pitcher pitcher". A full
            // template, not string surgery, so translators control word order.
            let tpl = _pitcherName.toLowerCase().indexOf("pitcher") >= 0
                ? TranslationManager.translate("steamplan.sentenceNamedPitcher", "Steam %1 of milk, using the %2 for %3")
                : TranslationManager.translate("steamplan.sentence", "Steam %1 of milk, using the %2 pitcher for %3")
            return tpl.arg(fmt(_milkStr, true)).arg(fmt(_pitcherName, true)).arg(fmt(_durStr, true))
        }
        var parts = []
        if (_milkStr !== "") parts.push(fmt(_milkStr, true))
        if (_pitcherName !== "") parts.push(fmt(_pitcherName, true))
        if (_durStr !== "") parts.push(fmt(_durStr, true))
        if (parts.length === 0) return ""
        return fmt(TranslationManager.translate("steamplan.prefix", "Steam"), false) + " " + parts.join(sep)
    }

    readonly property string text: _build(function(v, live) { return _argSafe(v) }, "  ·  ")
    // Escaping leaves emoji as raw codepoints, so they still need replaceEmojiWithImg.
    readonly property string _rich: Theme.replaceEmojiWithImg(_build(function(v, live) {
        var e = Theme.escapeHtml(_argSafe(v))
        return live ? ("<b>" + e + "</b>") : e
    }, Theme.bulletSep), Theme.bodyFont.pixelSize, true)

    implicitWidth: row.implicitWidth
    implicitHeight: row.implicitHeight

    // ShotPlanItem exposes the a11y node; this stops a role added here later from
    // creating a duplicate nested announcement.
    Accessible.ignored: true

    Row {
        id: row
        anchors.centerIn: parent
        spacing: Theme.spacingSmall

        ColoredIcon {
            anchors.verticalCenter: parent.verticalCenter
            source: "qrc:/icons/steam.svg"
            iconWidth: Theme.scaled(20)
            iconHeight: Theme.scaled(20)
            iconColor: Theme.textColor
            Accessible.ignored: true
        }

        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: root._rich
            textFormat: Text.StyledText
            font: Theme.bodyFont
            color: Theme.textColor
            elide: Text.ElideRight
            Accessible.ignored: true
        }
    }
}
