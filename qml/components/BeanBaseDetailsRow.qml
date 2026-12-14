// Bound: the details popup's inline Component reads `root`, and unbound ids resolve only in
// their own component (qtdeclarative qqmljsscopesbyid_p.h:326-333). No delegates here.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Decenza

// Compact Bean Base summary: thumbnail + "origin · variety · process" + tap for
// details. Zero footprint when the blob is empty (unlinked beans, legacy shots).
Item {
    id: root

    property string beanBaseJson: ""
    readonly property var bean: {
        if (!beanBaseJson || beanBaseJson.length === 0) return ({})
        try { return JSON.parse(beanBaseJson) } catch (e) { return ({}) }
    }
    readonly property bool hasData: bean.id !== undefined && bean.id !== ""

    readonly property var _summaryParts: {
        var parts = []
        if (bean.origin) parts.push(bean.origin)
        if (bean.variety) parts.push(bean.variety)
        if (bean.process) parts.push(bean.process)
        return parts
    }
    readonly property string summaryLine: _summaryParts.join("  ·  ")
    // HTML-escaped by the helper.
    readonly property string summaryLineRich: Theme.joinWithBullet(_summaryParts)

    visible: hasData
    implicitHeight: hasData ? Math.max(thumb.height, summaryColumn.implicitHeight) : 0
    implicitWidth: rowLayout.implicitWidth

    RowLayout {
        id: rowLayout
        anchors.fill: parent
        spacing: Theme.scaled(10)
        // A host may override root.visible; without this the fallback text would
        // paint into the zero-height (!hasData) box.
        visible: root.hasData

        // Bag thumbnail — collapses when missing or failing to load
        Image {
            id: thumb
            Layout.preferredWidth: status === Image.Ready ? Theme.scaled(44) : 0
            Layout.preferredHeight: Theme.scaled(44)
            visible: status === Image.Ready
            source: root.bean.image !== undefined ? root.bean.image : ""
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            Accessible.ignored: true
        }

        ColumnLayout {
            id: summaryColumn
            Layout.fillWidth: true
            spacing: Theme.scaled(1)

            Text {
                Layout.fillWidth: true
                // Both branches must be HTML-safe under StyledText. The translated fallback
                // is escaped too: community translations are uploaded unauthenticated, and an
                // unescaped remote <img> would be fetched by every user of that language.
                text: root.summaryLine.length > 0
                    ? root.summaryLineRich
                    : Theme.escapeHtml(TranslationManager.translate("beanbase.row.linked", "Linked to Bean Base"))
                textFormat: Text.StyledText
                color: Theme.textColor
                font.pixelSize: Theme.scaled(12)
                elide: Text.ElideRight
            }

            Text {
                Layout.fillWidth: true
                text: TranslationManager.translate("beanbase.row.tapForDetails", "Tap for bean details")
                color: Theme.textSecondaryColor
                font.pixelSize: Theme.scaled(10)
                elide: Text.ElideRight
            }
        }
    }

    AccessibleMouseArea {
        anchors.fill: parent
        enabled: root.hasData   // no dead tap target when there's nothing to open
        accessibleName: TranslationManager.translate("beanbase.row.accessible", "Bean details from Bean Base. Opens details dialog")
        accessibleItem: root
        onAccessibleClicked: (detailsLoader.ensure() as BeanBaseDetailsPopup)?.open()
    }

    // Built on first open: the row is on every shot review, the details rarely opened (#1976).
    OnDemandLoader {
        id: detailsLoader
        sourceComponent: Component {
            BeanBaseDetailsPopup {
                beanBaseJson: root.beanBaseJson
            }
        }
    }
}
