// Bound: the row delegate, its Loader and the `layer.effect` blocks read this file's ids.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Effects
import QtQml.Models
import Decenza

// Reorderable list (Profile favorites, Bean presets). Rows swap live while dragging; on
// release rowMoved(from, to) fires once, the consumer persists it, and the resulting NOTIFY
// rebuilds the DelegateModel to match.
//
//   model: QVariantList of row objects; selectedIndex: external index, or -1
//   removeConfirmFn(row, index): return false to cancel delete
//   trailingActionDelegate: root must be a FavoritesRowAction; row, live index and
//     selected state are bound onto it when it loads
Item {
    id: root

    property var model: []
    property int selectedIndex: -1
    property Component trailingActionDelegate: null
    property bool showDeleteButton: true

    // `row` is a QVariantMap, not a QObject, so `row.name` is the map key, not objectName.
    property var displayTextFn: function(row, index) { return row && row.name ? row.name : "" }
    property var accessibleNameFn: function(row, index) { return row && row.name ? row.name : "" }
    property var deleteAccessibleNameFn: function(row, index) {
        return TranslationManager.translate("favorites.accessible.remove", "Remove") + " " +
               (row && row.name ? row.name : "")
    }
    property var removeConfirmFn: function(row, index) { return true }

    // Consumers override with context-specific text (e.g. "rename preset").
    property string rowAccessibleDescription: TranslationManager.translate(
        "favorites.accessible.secondary_hint",
        "Double-tap or long-press to rename or reorder.")

    readonly property int rowHeight: Theme.scaled(60)
    readonly property int rowSpacing: Theme.scaled(8)

    implicitHeight: {
        var n = root.model ? root.model.length : 0
        if (n <= 0) return 0
        return n * rowHeight + (n - 1) * rowSpacing
    }

    property bool _dragging: false

    signal rowSelected(int index)
    signal rowLongPressed(int index)
    signal rowMoved(int from, int to)
    signal rowDeleted(int index)

    DelegateModel {
        id: visualModel
        model: root.model

        delegate: RepeaterDelegateItem {
            id: rowDelegate
            // RepeaterDelegateItem's required `itemIndex` stops model roles arriving as context
            // properties, so bare `modelData` would be undefined without this.
            required property var modelData

            width: listView.width
            height: root.rowHeight

            itemIndex: rowDelegate.DelegateModel.itemsIndex
            readonly property var rowData: modelData
            // selectedIndex is in the external model, so live swaps would make it jump mid-drag.
            readonly property bool selected: !root._dragging && (rowDelegate.itemIndex === root.selectedIndex)

            Rectangle {
                id: rowPill
                width: rowDelegate.width
                height: rowDelegate.height
                radius: Theme.scaled(8)
                color: rowDelegate.selected ? Theme.primaryColor : Theme.insetBackgroundColor
                border.color: dragArea.drag.active ? Theme.primaryColor : Theme.textSecondaryColor
                border.width: dragArea.drag.active ? 2 : 1
                scale: dragArea.drag.active ? 1.03 : 1.0
                z: dragArea.drag.active ? 10 : 1
                opacity: dragArea.drag.active ? 0.95 : 1.0

                Behavior on scale { NumberAnimation { duration: 120; easing.type: Easing.OutQuad } }

                Drag.active: dragArea.drag.active
                Drag.source: rowDelegate
                Drag.hotSpot.x: width / 2
                Drag.hotSpot.y: height / 2

                states: State {
                    when: dragArea.drag.active
                    ParentChange { target: rowPill; parent: listView }
                    AnchorChanges { target: rowPill; anchors.horizontalCenter: undefined; anchors.verticalCenter: undefined }
                }

                layer.enabled: dragArea.drag.active
                layer.smooth: true
                layer.effect: MultiEffect {
                    shadowEnabled: true
                    shadowColor: Theme.shadowColor
                    shadowBlur: 0.8
                    shadowVerticalOffset: 4
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.margins: Theme.scaled(10)
                    spacing: Theme.scaled(8)

                    // Drag handle. No TalkBack equivalent; consumers expose reorder via long-press.
                    Item {
                        Layout.preferredWidth: Theme.scaled(24)
                        Layout.preferredHeight: Theme.scaled(24)
                        Accessible.ignored: true

                        Image {
                            anchors.centerIn: parent
                            source: "qrc:/icons/list.svg"
                            sourceSize.width: Theme.scaled(18)
                            sourceSize.height: Theme.scaled(18)
                            opacity: rowDelegate.selected ? 1.0 : 0.5
                            layer.enabled: !rowDelegate.selected
                            layer.smooth: true
                            layer.effect: MultiEffect {
                                colorization: 1.0
                                colorizationColor: Theme.textSecondaryColor
                            }
                        }

                        MouseArea {
                            id: dragArea
                            anchors.fill: parent
                            anchors.margins: -Theme.scaled(6)
                            preventStealing: true
                            drag.target: rowPill
                            drag.axis: Drag.YAxis

                            property int _startIndex: -1

                            onPressed: {
                                _startIndex = rowDelegate.itemIndex
                                root._dragging = true
                            }

                            onReleased: {
                                autoScrollTimer.stop()
                                autoScrollTimer.vy = 0
                                var endIndex = rowDelegate.itemIndex
                                if (_startIndex >= 0 && endIndex !== _startIndex) {
                                    // Before clearing _dragging, or the highlight shows a stale
                                    // selectedIndex for a frame before the Settings update lands.
                                    root.rowMoved(_startIndex, endIndex)
                                }
                                root._dragging = false
                                _startIndex = -1
                            }

                            onCanceled: {
                                autoScrollTimer.stop()
                                autoScrollTimer.vy = 0
                                // Undo live swaps so the order matches the backing Settings list.
                                var currentIndex = rowDelegate.itemIndex
                                if (_startIndex >= 0 && currentIndex !== _startIndex) {
                                    visualModel.items.move(currentIndex, _startIndex, 1)
                                }
                                root._dragging = false
                                _startIndex = -1
                            }

                            onPositionChanged: {
                                if (!drag.active) return
                                var centerInList = rowPill.y + rowPill.height / 2 - listView.contentY
                                var band = Theme.scaled(50)
                                var maxVy = Theme.scaled(12)
                                if (centerInList < band) {
                                    autoScrollTimer.vy = -Math.min(maxVy, (band - centerInList) / 3)
                                    if (!autoScrollTimer.running) autoScrollTimer.start()
                                } else if (centerInList > listView.height - band) {
                                    autoScrollTimer.vy = Math.min(maxVy, (centerInList - (listView.height - band)) / 3)
                                    if (!autoScrollTimer.running) autoScrollTimer.start()
                                } else {
                                    autoScrollTimer.stop()
                                    autoScrollTimer.vy = 0
                                }
                            }
                        }
                    }

                    // Row label
                    Text {
                        Layout.fillWidth: true
                        text: root.displayTextFn(rowDelegate.rowData, rowDelegate.itemIndex)
                        color: rowDelegate.selected ? Theme.primaryContrastColor : Theme.textColor
                        font: Theme.bodyFont
                        elide: Text.ElideRight
                        Accessible.ignored: true
                    }

                    // Trailing action slot; contract bound onto the item (see FavoritesRowAction).
                    Loader {
                        id: trailingActionLoader
                        active: root.trailingActionDelegate !== null
                        visible: active
                        sourceComponent: root.trailingActionDelegate
                        Layout.preferredWidth: Theme.scaled(36)
                        Layout.preferredHeight: Theme.scaled(36)

                        onLoaded: {
                            var action = item as FavoritesRowAction
                            if (!action) {
                                // Hide rather than leave a button that looks live and does nothing.
                                WebDebugLogger.warn("App", "FavoritesListView", ["trailingActionDelegate does not "
                                             + "root at FavoritesRowAction — it will not render"].map(String).join(" "))
                                trailingActionLoader.visible = false
                                return
                            }
                            action.row = Qt.binding(function() { return rowDelegate.rowData })
                            action.rowIndex = Qt.binding(function() { return rowDelegate.itemIndex })
                            action.selected = Qt.binding(function() { return rowDelegate.selected })
                        }
                    }

                    // Delete button
                    StyledIconButton {
                        Layout.preferredWidth: Theme.scaled(36)
                        Layout.preferredHeight: Theme.scaled(36)
                        visible: root.showDeleteButton
                        icon.source: "qrc:/icons/cross.svg"
                        inactiveColor: Theme.errorColor
                        accessibleName: rowDelegate.rowData
                            ? root.deleteAccessibleNameFn(rowDelegate.rowData, rowDelegate.itemIndex) : ""

                        onClicked: {
                            if (!rowDelegate.rowData) return
                            if (root.removeConfirmFn(rowDelegate.rowData, rowDelegate.itemIndex)) {
                                root.rowDeleted(rowDelegate.itemIndex)
                            }
                        }
                    }
                }

                AccessibleTapHandler {
                    anchors.fill: parent
                    z: -1
                    accessibleName: rowDelegate.rowData
                        ? root.accessibleNameFn(rowDelegate.rowData, rowDelegate.itemIndex) : ""
                    accessibleDescription: root.rowAccessibleDescription
                    accessibleItem: rowPill
                    supportLongPress: true
                    supportDoubleClick: true
                    onAccessibleClicked: {
                        if (!rowDelegate.rowData) return
                        root.rowSelected(rowDelegate.itemIndex)
                    }
                    onAccessibleDoubleClicked: {
                        if (!rowDelegate.rowData) return
                        root.rowLongPressed(rowDelegate.itemIndex)
                    }
                    onAccessibleLongPressed: {
                        if (!rowDelegate.rowData) return
                        root.rowLongPressed(rowDelegate.itemIndex)
                    }
                }
            }

            // Live swap as the dragged pill enters this row.
            DropArea {
                anchors.fill: parent
                onEntered: function(drag) {
                    var src = drag.source as RepeaterDelegateItem
                    if (!src) return
                    var from = src.itemIndex
                    var to = rowDelegate.itemIndex
                    if (from !== to) visualModel.items.move(from, to, 1)
                }
            }
        }
    }

    ListView {
        id: listView
        anchors.fill: parent
        clip: true
        model: visualModel
        spacing: root.rowSpacing
        boundsBehavior: Flickable.StopAtBounds
        interactive: !root._dragging

        moveDisplaced: Transition {
            NumberAnimation { properties: "x,y"; duration: 180; easing.type: Easing.OutQuad }
        }

        Timer {
            id: autoScrollTimer
            interval: 16
            repeat: true
            property real vy: 0
            onTriggered: {
                var maxY = Math.max(0, listView.contentHeight - listView.height)
                listView.contentY = Math.max(0, Math.min(maxY, listView.contentY + vy))
            }
        }
    }
}
