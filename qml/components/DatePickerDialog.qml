// The MonthGrid day delegate reads this file's ids (`root`, `monthGrid`); Bound makes
// them statically resolvable. It and the DayOfWeekRow delegate both already declare
// their one injected role, `model`, required, so Bound cannot break role injection
// here. (The DayOfWeekRow delegate reads no file id; it only needs its role.)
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
    // Month index (year * 12 + month) of today, the last month a no-future
    // picker can show.
    readonly property int _todayMonthIndex: new Date().getFullYear() * 12 + new Date().getMonth()
    readonly property int _shownMonthIndex: monthGrid.year * 12 + monthGrid.month
    // The day cells' accessible names, in the system's long date pattern. Formatting with
    // the system locale itself queries the OS per call (~0.1 ms on a Mac, 42 cells per
    // month); the same locale by name formats from Qt's own data. Not Qt.formatDate,
    // which names months in English (QDate::toString uses QLocale::c()).
    readonly property var _dayNameLocale: Qt.locale(Qt.locale().name)
    readonly property string _dayNameFormat: Qt.locale().dateFormat(Locale.LongFormat)

    signal dateSelected(string dateString)

    function openWithDate(dateString) {
        // Defocus any focused text field before the dialog opens. Qt Dialog records
        // the active focus item when opening and restores it on close. If a text field
        // has focus here, closing the dialog would restore focus to it and re-show
        // the keyboard. Clearing focus first means there is nothing keyboard-triggering
        // to restore.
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
        // Default to today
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

    // When the dialog closes, Qt restores focus to whatever was focused before it opened
    // (e.g. the date text field the user clicked before tapping the calendar button).
    // Restoring focus to a TextField automatically shows the keyboard. Hide it here —
    // the user just used a picker and does not want to type.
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

        // Header with year + month navigation. The double-chevron buttons jump a
        // whole year so the user need not tap through twelve months to reach a
        // past roast/freeze date — a win for sighted and screen-reader users alike.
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

        // Calendar grid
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
                        if (dayDelegate.isToday) return Theme.primaryColor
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
                    color: dayDelegate.isSelected ? Theme.primaryContrastColor : Theme.primaryColor
                    visible: dayDelegate.isToday
                }

                Accessible.role: Accessible.Button
                Accessible.name: new Date(dayDelegate.model.year, dayDelegate.model.month, dayDelegate.model.day)
                    .toLocaleDateString(root._dayNameLocale, root._dayNameFormat)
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
