import QtQuick
import QtQuick.Layouts
import Decenza

// One caption-over-value row in the shot page's recipe card; hidden when the
// value is empty so absent components leave no gap.
ColumnLayout {
    id: rf
    property string fieldLabel: ""
    property string value: ""
    Layout.fillWidth: true
    spacing: 0
    visible: rf.value !== ""
    Text {
        text: rf.fieldLabel
        font: Theme.captionFont
        color: Theme.textSecondaryColor
        Accessible.ignored: true
    }
    Text {
        Layout.fillWidth: true
        text: rf.value
        font: Theme.bodyFont
        color: Theme.textColor
        wrapMode: Text.WordWrap
        Accessible.ignored: true
    }
}
