// `component` declares an inline component, so ids from this file are not statically
// resolvable inside it without this pragma. No delegate in this file takes model roles.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Effects
import QtQuick.Layouts
import Decenza

// The tablet and scale battery widgets: a level icon, the reading, and in full
// mode a label. Each widget sets the properties under "Set by each widget".
LayoutWidgetItem {
    id: root

    // Set by each widget.
    property string widgetType
    property string iconSource
    property color levelColor
    property string displayText
    property string accessibleText
    property string label

    // Unset keeps the icon and value ("icon", the schema default); "text" shows the
    // value only. A named colour replaces the charge-level colour in every state.
    readonly property string displayMode: (modelData && modelData.displayMode)
        ? modelData.displayMode : LayoutService.defaultDisplayModeForType(widgetType)
    readonly property string colorChoice: (modelData && modelData.color) ? modelData.color : "default"
    readonly property bool hasColorOverride: WidgetColor.isOverride(colorChoice)

    implicitWidth: isCompact ? compactContent.implicitWidth : fullContent.implicitWidth
    implicitHeight: isCompact ? compactContent.implicitHeight : fullContent.implicitHeight

    Accessible.role: Accessible.StaticText
    Accessible.name: root.accessibleText
    Accessible.focusable: true

    component Reading: Row {
        property font font
        spacing: Theme.spacingSmall

        Image {
            visible: root.displayMode !== "text"
            anchors.verticalCenter: parent.verticalCenter
            source: root.iconSource
            sourceSize.width: parent.font.pixelSize
            sourceSize.height: parent.font.pixelSize
            Accessible.ignored: true
            // The icons are white strokes: tint them on a light theme, and to the override colour.
            layer.enabled: root.hasColorOverride || !Settings.theme.isDarkMode
            layer.smooth: true
            layer.effect: MultiEffect {
                colorization: 1.0
                colorizationColor: root.hasColorOverride ? root.levelColor : Theme.textColor
            }
        }

        Text {
            text: root.displayText
            color: root.levelColor
            font: parent.font
            Accessible.ignored: true
        }
    }

    component Announcer: AccessibleMouseArea {
        anchors.fill: parent
        accessibleName: root.accessibleText
        onAccessibleClicked: {
            if (AccessibilityManager.enabled)
                AccessibilityManager.announceLabel(root.accessibleText)
        }
    }

    // --- COMPACT MODE ---
    Item {
        id: compactContent
        visible: root.isCompact
        anchors.fill: parent
        implicitWidth: compactRow.implicitWidth
        implicitHeight: compactRow.implicitHeight
        Accessible.ignored: true

        Reading {
            id: compactRow
            anchors.centerIn: parent
            font: Theme.bodyFont
        }

        Announcer {
            anchors.margins: -Theme.spacingSmall
            accessibleItem: compactContent
        }
    }

    // --- FULL MODE ---
    Item {
        id: fullContent
        visible: !root.isCompact
        anchors.fill: parent
        implicitWidth: fullColumn.implicitWidth
        implicitHeight: fullColumn.implicitHeight
        Accessible.ignored: true

        ColumnLayout {
            id: fullColumn
            anchors.centerIn: parent
            spacing: Theme.spacingSmall

            Reading {
                Layout.alignment: Qt.AlignHCenter
                font: Theme.valueFont
            }

            Text {
                Layout.alignment: Qt.AlignHCenter
                text: root.label
                color: Theme.textSecondaryColor
                font: Theme.labelFont
                Accessible.ignored: true
            }
        }

        Announcer {
            accessibleItem: fullContent
        }
    }
}
