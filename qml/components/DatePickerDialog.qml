// Bound: the day delegate reads `root` and `monthGrid`; both delegates declare `model` required.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza
import "DateUtils.js" as DateUtils

DecenzaDialog {
    id: root
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Theme.scaled(320)
    modal: true
    padding: 0

    property date selectedDate: new Date()
    // Bag lifecycle dates (roast, freeze, thaw, open) can't be in the future.
    property bool allowFuture: true
    // Earliest selectable ISO date ("" = none), e.g. a thaw can't predate the freeze.
    property string minimumIso: ""
    // What the date is for, shown above the month ("" = none).
    property string heading: ""
    // A legacy free-text date (e.g. a roast date "09/01/2026") is no minimum.
    readonly property bool _hasMinimum: DateUtils.isIsoDate(minimumIso)
    readonly property int _minimumMonthIndex: _hasMinimum
        ? parseInt(minimumIso.substring(0, 4)) * 12 + parseInt(minimumIso.substring(5, 7)) - 1 : -1
    // year * 12 + month; the last month a no-future picker can show.
    readonly property int _todayMonthIndex: new Date().getFullYear() * 12 + new Date().getMonth()
    readonly property int _shownMonthIndex: monthGrid.year * 12 + monthGrid.month
    // The day cells' accessible names, in the system's long pattern: formatting with the
    // system locale cost ~16 ms per open over the 42 cells (see DateUtils.formattingLocale).
    readonly property string _dayNameFormat: Qt.locale().dateFormat(Locale.LongFormat)

    signal dateSelected(string dateString)

    function openWithDate(dateString) {
        // Dialog restores the prior focus item on close; a focused text field would
        // re-show the keyboard, so clear it first.
        var overlay = Overlay.overlay
        if (overlay) {
            let win = overlay.Window.window
            if (win && win.activeFocusItem) {
                win.activeFocusItem.focus = false
            }
        }
        Keyboard.hide()

        dateString = DateUtils.normalizeDateString(dateString || "")

        if (dateString && dateString.length === 10) {
            let parts = dateString.split("-")
            let d = new Date(parseInt(parts[0]), parseInt(parts[1]) - 1, parseInt(parts[2]))
            if (!isNaN(d.getTime())) {
                selectedDate = d
                monthGrid.month = d.getMonth()
                monthGrid.year = d.getFullYear()
                open()
                return
            }
        }
        var today = new Date()
        selectedDate = today
        monthGrid.month = today.getMonth()
        monthGrid.year = today.getFullYear()
        open()
    }

    onOpened: {
        if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled) {
            AccessibilityManager.announce(
                TranslationManager.translate("datepicker.opened", "Date picker. Use arrows to change month.")
            )
        }
    }

    // Restored focus on a TextField re-shows the keyboard; the user just used a picker.
    onClosed: Qt.callLater(function() { Keyboard.hide() })

    background: Rectangle {
        color: Theme.surfaceColor
        radius: Theme.cardRadius
        border.width: 1
        border.color: Theme.borderColor
    }

    contentItem: ColumnLayout {
        spacing: 0

        Text {
            visible: root.heading.length > 0
            Layout.fillWidth: true
            Layout.topMargin: Theme.scaled(12)
            Layout.leftMargin: Theme.scaled(12)
            Layout.rightMargin: Theme.scaled(12)
            text: root.heading
            font: Theme.bodyFont
            color: Theme.textColor
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignHCenter
        }

        // Year and month navigation; the double chevrons jump a year.
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: Theme.scaled(12)
            spacing: Theme.scaled(4)

            AccessibleButton {
                Layout.preferredWidth: Theme.scaled(32)
                Layout.preferredHeight: Theme.scaled(36)
                text: "<<"
                accessibleName: TranslationManager.translate("datepicker.previousYear", "Previous year")
                enabled: root._minimumMonthIndex < 0 || root._shownMonthIndex - 12 >= root._minimumMonthIndex
                leftPadding: Theme.scaled(2)
                rightPadding: Theme.scaled(2)
                onClicked: monthGrid.year--
            }

            AccessibleButton {
                Layout.preferredWidth: Theme.scaled(32)
                Layout.preferredHeight: Theme.scaled(36)
                text: "<"
                accessibleName: TranslationManager.translate("datepicker.previousMonth", "Previous month")
                enabled: root._minimumMonthIndex < 0 || root._shownMonthIndex > root._minimumMonthIndex
                leftPadding: Theme.scaled(2)
                rightPadding: Theme.scaled(2)
                onClicked: {
                    if (monthGrid.month === 0) {
                        monthGrid.month = 11
                        monthGrid.year--
                    } else {
                        monthGrid.month--
                    }
                }
            }

            Text {
                Layout.fillWidth: true
                text: new Date(monthGrid.year, monthGrid.month).toLocaleDateString(Qt.locale(), "MMMM yyyy")
                font: Theme.subtitleFont
                color: Theme.textColor
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                Accessible.ignored: true
            }

            AccessibleButton {
                Layout.preferredWidth: Theme.scaled(32)
                Layout.preferredHeight: Theme.scaled(36)
                text: ">"
                accessibleName: TranslationManager.translate("datepicker.nextMonth", "Next month")
                enabled: root.allowFuture || root._shownMonthIndex < root._todayMonthIndex
                leftPadding: Theme.scaled(2)
                rightPadding: Theme.scaled(2)
                onClicked: {
                    if (monthGrid.month === 11) {
                        monthGrid.month = 0
                        monthGrid.year++
                    } else {
                        monthGrid.month++
                    }
                }
            }

            AccessibleButton {
                Layout.preferredWidth: Theme.scaled(32)
                Layout.preferredHeight: Theme.scaled(36)
                text: ">>"
                accessibleName: TranslationManager.translate("datepicker.nextYear", "Next year")
                enabled: root.allowFuture || root._shownMonthIndex + 12 <= root._todayMonthIndex
                leftPadding: Theme.scaled(2)
                rightPadding: Theme.scaled(2)
                onClicked: monthGrid.year++
            }
        }

        // Day-of-week headers
        DayOfWeekRow {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.scaled(12)
            Layout.rightMargin: Theme.scaled(12)
            locale: Qt.locale()

            delegate: Text {
                required property var model
                text: model.shortName
                font: Theme.captionFont
                color: Theme.textSecondaryColor
                horizontalAlignment: Text.AlignHCenter
                Accessible.ignored: true
            }
        }

        MonthGrid {
            id: monthGrid
            Layout.fillWidth: true
            Layout.leftMargin: Theme.scaled(12)
            Layout.rightMargin: Theme.scaled(12)
            Layout.bottomMargin: Theme.scaled(8)
            locale: Qt.locale()

            delegate: Rectangle {
                id: dayDelegate
                required property var model

                implicitWidth: Theme.scaled(36)
                implicitHeight: Theme.scaled(36)
                radius: Theme.scaled(18)

                property bool isSelected: model.day === root.selectedDate.getDate() &&
                                          model.month === root.selectedDate.getMonth() &&
                                          model.year === root.selectedDate.getFullYear()
                property bool isToday: {
                    var today = new Date()
                    return model.day === today.getDate() &&
                           model.month === today.getMonth() &&
                           model.year === today.getFullYear()
                }
                property bool isCurrentMonth: model.month === monthGrid.month
                readonly property string iso: DateUtils.toIso(new Date(model.year, model.month, model.day))
                property bool selectable: isCurrentMonth && (root.allowFuture || iso <= DateUtils.toIso())
                    && (!root._hasMinimum || iso >= root.minimumIso)

                color: isSelected ? Theme.primaryColor : "transparent"

                Text {
                    anchors.centerIn: parent
                    text: dayDelegate.model.day
                    font.pixelSize: Theme.scaled(14)
                    font.family: Theme.bodyFont.family
                    font.bold: dayDelegate.isToday
                    color: {
                        if (dayDelegate.isSelected) return Theme.primaryContrastColor
                        if (!dayDelegate.isCurrentMonth) return Theme.textSecondaryColor
                        if (dayDelegate.isToday) return Theme.primaryTextColor
                        return Theme.textColor
                    }
                    opacity: dayDelegate.selectable ? 1.0 : 0.4
                    Accessible.ignored: true
                }

                // Today underline indicator
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: Theme.scaled(4)
                    width: Theme.scaled(16)
                    height: Theme.scaled(2)
                    radius: 1
                    color: dayDelegate.isSelected ? Theme.primaryContrastColor : Theme.primaryTextColor
                    visible: dayDelegate.isToday
                }

                Accessible.role: Accessible.Button
                Accessible.name: new Date(dayDelegate.model.year, dayDelegate.model.month, dayDelegate.model.day)
                    .toLocaleDateString(DateUtils.formattingLocale(), root._dayNameFormat)
                Accessible.ignored: !dayDelegate.selectable
                Accessible.focusable: true
                Accessible.onPressAction: dayArea.clicked(null)

                MouseArea {
                    id: dayArea
                    anchors.fill: parent
                    onClicked: {
                        if (dayDelegate.selectable) {
                            let d = new Date(dayDelegate.model.year, dayDelegate.model.month, dayDelegate.model.day)
                            root.selectedDate = d
                            root.dateSelected(DateUtils.toIso(d))
                            root.close()
                        }
                    }
                }
            }
        }

        // Bottom buttons
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: Theme.scaled(12)
            Layout.topMargin: 0
            spacing: Theme.scaled(8)

            AccessibleButton {
                text: TranslationManager.translate("datepicker.today", "Today")
                accessibleName: TranslationManager.translate("datepicker.selectToday", "Select today's date")
                primary: true
                Layout.fillWidth: true
                onClicked: {
                    root.selectedDate = new Date()
                    root.dateSelected(DateUtils.toIso())
                    root.close()
                }
            }

            AccessibleButton {
                text: TranslationManager.translate("datepicker.clear", "Clear")
                accessibleName: TranslationManager.translate("datepicker.clearDate", "Clear date")
                Layout.fillWidth: true
                onClicked: {
                    root.dateSelected("")
                    root.close()
                }
            }
        }
    }
}
