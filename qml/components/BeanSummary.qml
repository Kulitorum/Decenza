import QtQuick
import QtQuick.Layouts
import Decenza

// One-line bean summary:
//   canonical-linked  ->  "{coffee} · {origin} · {process} · Roasted <date> [· Thawed/Frozen/Opened]" + verified badge
//   history only      ->  "{roaster} {coffee} · Roasted <date> [· …]" + "Link to Bean Base" nudge
//
// Roast shows the date, not days-since: frozen beans make that age misleading.
// Thawed/Opened add days-since, the freshness clock for the current portion.
Item {
    id: root

    // false = live DYE state; true = the shot-snapshot properties below
    property bool useShotData: false

    // The "Link to Bean Base" nudge becomes a tappable link emitting linkRequested();
    // otherwise it is a passive hint.
    property bool linkable: false
    property string roasterName: ""
    property string coffeeName: ""
    property string roastDate: ""
    property string roastLevel: ""
    property string beanBaseData: ""
    property string frozenDate: ""
    property string defrostDate: ""
    // When the current portion was first used; a snapshot can carry it with
    // frozenDate and defrostDate.
    property string openedDate: ""
    // The ISO date ages are measured to in shot mode ("" = today).
    property string referenceDate: ""

    readonly property string effRoaster: useShotData ? roasterName : (RecipeContext.preferences.dyeBeanBrand || "")
    readonly property string effCoffee: useShotData ? coffeeName : (RecipeContext.preferences.dyeBeanType || "")
    readonly property string effRoastDate: useShotData ? roastDate : (RecipeContext.preferences.dyeRoastDate || "")
    readonly property string effBeanBaseData: useShotData ? beanBaseData : (RecipeContext.preferences.dyeBeanBaseData || "")
    readonly property string effFrozenDate: useShotData ? frozenDate : (RecipeContext.preferences.activeBagFrozenDate || "")
    readonly property string effDefrostDate: useShotData ? defrostDate : (RecipeContext.preferences.activeBagDefrostDate || "")
    readonly property string effOpenedDate: useShotData ? openedDate : (RecipeContext.preferences.activeBagOpenedDate || "")

    readonly property var beanBase: {
        if (!effBeanBaseData || effBeanBaseData.length === 0) return ({})
        try { return JSON.parse(effBeanBaseData) } catch (e) { return ({}) }
    }

    // Any non-empty blob field counts: bag blobs carry attributes without an id,
    // shot blobs carry an id.
    readonly property bool canonical: {
        if (!useShotData && (RecipeContext.preferences.dyeBeanBaseId || "").length > 0) return true
        for (let k in beanBase) {
            if (beanBase[k] !== undefined && String(beanBase[k]).length > 0) return true
        }
        return false
    }

    readonly property bool hasBeans: {
        if (!useShotData && BagService.activeBagId > 0) return true
        return effRoaster.length > 0 || effCoffee.length > 0
    }

    readonly property var _parts: {
        if (!hasBeans) return []
        var parts = []
        if (canonical) {
            // The coffee name carries identity; the roaster is implied
            if (effCoffee.length > 0) parts.push(effCoffee)
            else if (effRoaster.length > 0) parts.push(effRoaster)
            if (beanBase.origin) parts.push(String(beanBase.origin))
            if (beanBase.process) parts.push(String(beanBase.process))
        } else {
            let name = [effRoaster, effCoffee].filter(function(s) { return s && s.length > 0 }).join(" ")
            if (name.length > 0) parts.push(name)
        }
        parts = parts.concat(BagLifecycleLabels.describe(BagService.lifecycleParts({
            "roastDate": effRoastDate, "frozenDate": effFrozenDate,
            "defrostDate": effDefrostDate, "openedDate": effOpenedDate },
            useShotData ? referenceDate : "")))
        return parts
    }

    // For the accessibility label (no markup).
    readonly property string summaryText: {
        var _ = TranslationManager.translationVersion
        if (!hasBeans)
            return TranslationManager.translate("beans.summary.noBeans", "No beans selected")
        return _parts.join("  ·  ")
    }

    // Bean names may hold emoji: left as raw codepoints in StyledText, a colour emoji
    // reaches the platform renderer (the macOS crash path). allowMarkup is true because
    // the input is markup built here, with user data HTML-escaped.
    readonly property string summaryRich:
        Theme.replaceEmojiWithImg(
            hasBeans ? Theme.joinWithBullet(_parts) : Theme.escapeHtml(summaryText),
            Theme.bodyFont.pixelSize, true)

    signal linkRequested()

    implicitHeight: contentColumn.implicitHeight
    implicitWidth: contentColumn.implicitWidth

    Accessible.role: Accessible.StaticText
    Accessible.name: canonical && hasBeans
        ? summaryText + ", " + TranslationManager.translate("beans.summary.accessible.verified", "linked to Bean Base")
        : summaryText
    Accessible.focusable: true

    ColumnLayout {
        id: contentColumn
        anchors.left: parent.left
        anchors.right: parent.right
        spacing: Theme.scaled(2)

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.scaled(6)

            // Canonical verified badge
            ColoredIcon {
                visible: root.canonical && root.hasBeans
                source: "qrc:/icons/tick.svg"
                iconWidth: Theme.scaled(14)
                iconHeight: Theme.scaled(14)
                iconColor: Theme.primaryColor
                Accessible.ignored: true
            }

            Text {
                Layout.fillWidth: true
                text: root.summaryRich
                textFormat: Text.StyledText
                font: Theme.bodyFont
                color: root.hasBeans ? Theme.textColor : Theme.textSecondaryColor
                elide: Text.ElideRight
                Accessible.ignored: true
            }
        }

        // Link nudge for non-canonical beans
        Item {
            id: linkNudge
            visible: root.hasBeans && !root.canonical
            Layout.fillWidth: true
            implicitHeight: nudgeText.implicitHeight
            implicitWidth: nudgeText.implicitWidth

            Tr {
                id: nudgeText
                key: "beans.summary.linkNudge"
                fallback: "Link to Bean Base"
                // Not `font:` plus font.underline: a QML conflict (QML_GOTCHAS.md)
                font.family: Theme.captionFont.family
                font.pixelSize: Theme.captionFont.pixelSize
                font.underline: root.linkable
                color: root.linkable ? Theme.primaryColor : Theme.textSecondaryColor
                Accessible.ignored: true
            }

            AccessibleMouseArea {
                anchors.fill: parent
                enabled: root.linkable
                visible: root.linkable
                accessibleName: nudgeText.text
                accessibleItem: linkNudge
                onAccessibleClicked: root.linkRequested()
            }
        }
    }
}
