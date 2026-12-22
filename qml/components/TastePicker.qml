// The two chip Components read this file's `root` id; Bound makes it statically
// resolvable. Their shared TasteChip type already declares its one injected role,
// `modelData`, required, so Bound cannot break role injection here.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Decenza

/**
 * The one taste UI, shared by the AI taste intake dialog and the post-shot review
 * page (add-ai-taste-intake). Tapping a selected chip clears it.
 *
 *   tasteBalance: "sour"|"balanced"|"bitter"|""
 *   tasteBody:    "thin"|"medium"|"heavy"|""
 *   overall:      RatingInput 25/50/75/100, 0 = unset
 */
ColumnLayout {
    id: root

    // Two-way: callers bind and read these.
    property string tasteBalance: ""
    property string tasteBody: ""
    property int overall: 0

    property bool showExtraction: true
    property bool showBody: true
    property bool showOverall: true

    // User taps only, not binding changes, so callers can persist immediately.
    signal tasteBalanceModified(string value)
    signal tasteBodyModified(string value)
    signal overallModified(int value)

    spacing: Theme.spacingMedium

    Tr { id: trExtraction; key: "tasteIntake.extraction"; fallback: "Taste"; visible: false }
    Tr { id: trBody;       key: "tasteIntake.body";       fallback: "Body"; visible: false }
    Tr { id: trOverall;    key: "tasteIntake.overall";    fallback: "Overall"; visible: false }
    Tr { id: trSour;       key: "tasteIntake.sour";       fallback: "Sour"; visible: false }
    Tr { id: trBalanced;   key: "tasteIntake.balanced";   fallback: "Balanced"; visible: false }
    Tr { id: trBitter;     key: "tasteIntake.bitter";     fallback: "Bitter"; visible: false }
    Tr { id: trThin;       key: "tasteIntake.thin";       fallback: "Thin"; visible: false }
    Tr { id: trMedium;     key: "tasteIntake.medium";     fallback: "Medium"; visible: false }
    Tr { id: trHeavy;      key: "tasteIntake.heavy";      fallback: "Heavy"; visible: false }

    // ---- Extraction row --------------------------------------------------
    ColumnLayout {
        Layout.fillWidth: true
        visible: root.showExtraction
        spacing: Theme.spacingSmall

        Text {
            text: trExtraction.text
            font.pixelSize: Theme.scaled(13)
            color: Theme.textSecondaryColor
            Accessible.ignored: true
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingSmall
            Repeater {
                model: [
                    { value: "sour",     label: trSour.text,     icon: "qrc:/icons/taste-sour.svg" },
                    { value: "balanced", label: trBalanced.text, icon: "qrc:/icons/taste-balanced.svg" },
                    { value: "bitter",   label: trBitter.text,   icon: "qrc:/icons/taste-bitter.svg" }
                ]
                delegate: chipComponent
            }
        }
    }

    // ---- Body row --------------------------------------------------------
    ColumnLayout {
        Layout.fillWidth: true
        visible: root.showBody
        spacing: Theme.spacingSmall

        Text {
            text: trBody.text
            font.pixelSize: Theme.scaled(13)
            color: Theme.textSecondaryColor
            Accessible.ignored: true
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingSmall
            Repeater {
                model: [
                    { value: "thin",   label: trThin.text,   icon: "qrc:/icons/body-thin.svg" },
                    { value: "medium", label: trMedium.text, icon: "qrc:/icons/body-medium.svg" },
                    { value: "heavy",  label: trHeavy.text,  icon: "qrc:/icons/body-heavy.svg" }
                ]
                delegate: bodyChipComponent
            }
        }
    }

    // ---- Overall row ------------------------------------------------------
    ColumnLayout {
        Layout.fillWidth: true
        visible: root.showOverall
        spacing: Theme.spacingSmall

        Text {
            text: trOverall.text
            font.pixelSize: Theme.scaled(13)
            color: Theme.textSecondaryColor
            Accessible.ignored: true
        }
        RatingInput {
            Layout.fillWidth: true
            value: root.overall
            accessibleName: trOverall.text
            onValueModified: function(newValue) {
                root.overall = newValue
                root.overallModified(newValue)
            }
        }
    }

    // Extraction chip
    Component {
        id: chipComponent
        TasteChip {
            selected: root.tasteBalance === modelData.value
            onTapped: {
                var v = selected ? "" : modelData.value
                root.tasteBalance = v
                root.tasteBalanceModified(v)
            }
        }
    }

    // Body chip
    Component {
        id: bodyChipComponent
        TasteChip {
            selected: root.tasteBody === modelData.value
            onTapped: {
                var v = selected ? "" : modelData.value
                root.tasteBody = v
                root.tasteBodyModified(v)
            }
        }
    }

    // Mirrors the recipe wizard's selectable option cards.
    component TasteChip: Rectangle {
        id: chip
        required property var modelData
        property bool selected: false
        signal tapped()

        Layout.fillWidth: true
        Layout.preferredHeight: Theme.scaled(56)
        radius: Theme.cardRadius
        color: selected ? Qt.rgba(Theme.primaryColor.r, Theme.primaryColor.g,
                                  Theme.primaryColor.b, 0.14)
                        : Theme.cardBackgroundColor
        border.color: selected ? Theme.primaryColor : Theme.borderColor
        border.width: selected ? 2 : 1

        RowLayout {
            anchors.centerIn: parent
            spacing: Theme.spacingSmall

            ColoredIcon {
                Layout.preferredWidth: Theme.scaled(22)
                Layout.preferredHeight: Theme.scaled(22)
                source: chip.modelData.icon
                iconWidth: Theme.scaled(22)
                iconHeight: Theme.scaled(22)
                iconColor: chip.selected ? Theme.primaryTextColor : Theme.textSecondaryColor
            }
            Text {
                text: chip.modelData.label
                font: Theme.bodyFont
                color: chip.selected ? Theme.primaryTextColor : Theme.textColor
                Accessible.ignored: true
            }
        }

        AccessibleMouseArea {
            anchors.fill: parent
            accessibleName: chip.modelData.label
            accessibleItem: chip
            accessibleChecked: chip.selected
            onAccessibleClicked: chip.tapped()
        }
    }
}
