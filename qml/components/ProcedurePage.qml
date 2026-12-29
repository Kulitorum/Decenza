pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import QtQuick.Layouts
import Decenza

// The look of every guided maintenance and calibration procedure: its steps on the left, and the
// step to do now, or the run in progress, on the right. It knows nothing about the machine.
T.Page {
    id: page

    required property string pageTitle
    // Step titles in order, and the one to do now. steps.length: all are done.
    property var steps: []
    property int step: 0

    // Emoji.
    property string icon: ""
    required property string heading
    property string instructions: ""
    // Lines under the instructions, each {text} with a title if it has one.
    property var points: []

    property bool running: false
    // 0 to 1; below 0 the machine does not say.
    property real progress: -1
    property string status: ""
    // {label, value, color, large}
    property var readings: []

    // What could go wrong in this step, what the page waits for, and what did go wrong.
    property string caution: ""
    property string notice: ""
    property string problem: ""

    default property alias content: extra.data
    property alias actions: actionRow.data

    // Opened by the machine, on a screen that did not start the run: the page shows the run and
    // then leaves, and the procedure itself stays with the screen that did.
    property bool following: false

    function clock(seconds: real): string {
        const whole = Math.max(0, Math.ceil(seconds))
        return Math.floor(whole / 60) + ":" + String(whole % 60).padStart(2, "0")
    }

    // Why the machine cannot start; "" when it can.
    function blockedText(reason: string): string {
        switch (reason) {
        case "": return ""
        case "disconnected": return TranslationManager.translate("machineProcedure.disconnected", "The machine is not connected.")
        case "asleep": return TranslationManager.translate("machineProcedure.asleep", "The machine is asleep. Wake it first.")
        case "heating": return TranslationManager.translate("machineProcedure.heating", "The machine is heating. Wait until it is ready.")
        default: return TranslationManager.translate("machineProcedure.busy", "The machine is busy. Wait until it is done.")
        }
    }

    background: ThemedPageBackground {}
    focus: true
    StackView.onActivated: page.forceActiveFocus()

    onHeadingChanged: AccessibilityManager.announce(heading)
    onCautionChanged: if (caution.length > 0) AccessibilityManager.announce(caution)
    onNoticeChanged: if (notice.length > 0) AccessibilityManager.announce(notice)
    onProblemChanged: if (problem.length > 0) AccessibilityManager.announce(problem, true)

    // Not primaryColor, which the light theme keeps too pale to see here.
    readonly property color _accent: Theme.primaryTextColor
    readonly property bool _wide: width >= Theme.scaled(720) && steps.length > 0

    component Line: Text {
        Layout.fillWidth: true
        visible: text.length > 0
        color: Theme.textColor
        font: Theme.bodyFont
        wrapMode: Text.WordWrap
        horizontalAlignment: Text.AlignHCenter
        Accessible.role: Accessible.StaticText
        Accessible.name: text
    }

    RowLayout {
        anchors.fill: parent
        anchors.margins: Theme.standardMargin
        anchors.topMargin: Theme.pageTopMargin
        anchors.bottomMargin: Theme.bottomBarHeight + Theme.spacingMedium
        spacing: Theme.spacingMedium

        ColumnLayout {
            Layout.preferredWidth: Theme.scaled(250)
            Layout.fillWidth: false
            Layout.alignment: Qt.AlignTop
            visible: page._wide
            spacing: Theme.spacingSmall

            Repeater {
                model: page.steps

                Rectangle {
                    id: stepRow
                    required property string modelData
                    required property int index
                    readonly property bool current: index === page.step
                    readonly property bool done: index < page.step

                    Layout.fillWidth: true
                    implicitHeight: Math.max(Theme.scaled(44), stepTitle.implicitHeight + Theme.spacingMedium)
                    radius: Theme.scaled(10)
                    color: current ? Qt.rgba(page._accent.r, page._accent.g, page._accent.b, 0.18)
                                   : "transparent"

                    Accessible.role: Accessible.ListItem
                    Accessible.name: TranslationManager.translate("procedure.step", "Step %1 of %2")
                        .arg(index + 1).arg(page.steps.length) + ". " + modelData
                        + (done ? ". " + TranslationManager.translate("procedure.done", "Done") : "")

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: Theme.spacingSmall
                        anchors.rightMargin: Theme.spacingSmall
                        spacing: Theme.scaled(10)

                        Rectangle {
                            Layout.preferredWidth: Theme.scaled(28)
                            Layout.preferredHeight: Theme.scaled(28)
                            radius: width / 2
                            color: stepRow.current ? page._accent : "transparent"
                            border.width: stepRow.current || stepRow.done ? 0 : 1
                            border.color: Theme.borderColor

                            Text {
                                anchors.centerIn: parent
                                visible: !stepRow.done
                                text: stepRow.index + 1
                                color: stepRow.current ? Theme.textOnFill(page._accent) : Theme.textSecondaryColor
                                font: Theme.labelFont
                                Accessible.ignored: true
                            }

                            Image {
                                anchors.fill: parent
                                visible: stepRow.done
                                source: Theme.emojiToImage("✅")
                                sourceSize.width: Theme.scaled(28)
                                sourceSize.height: Theme.scaled(28)
                                Accessible.ignored: true
                            }
                        }

                        Text {
                            id: stepTitle
                            Layout.fillWidth: true
                            text: stepRow.modelData
                            color: stepRow.current ? Theme.textColor : Theme.textSecondaryColor
                            font: Theme.bodyFont
                            wrapMode: Text.WordWrap
                            Accessible.ignored: true
                        }
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: Theme.cardBackgroundColor
            radius: Theme.cardRadius

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: Theme.spacingLarge
                spacing: Theme.spacingMedium

                ScrollView {
                    id: scroll
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    contentWidth: availableWidth
                    contentHeight: body.implicitHeight
                    // Not effectiveScrollBarWidth: the text would then wrap by whether the bar shows,
                    // and the bar show by how the text wraps.
                    readonly property real gutter: ScrollBar.vertical.width
                    leftPadding: gutter
                    rightPadding: gutter
                    clip: true

                    Item {
                        width: scroll.availableWidth
                        height: Math.max(scroll.availableHeight, body.implicitHeight)

                        ColumnLayout {
                            id: body
                            anchors.centerIn: parent
                            width: Math.min(parent.width, Theme.scaled(620))
                            spacing: Theme.spacingMedium

                            Line {
                                text: page.steps.length > 0 && !page._wide
                                    ? TranslationManager.translate("procedure.step", "Step %1 of %2")
                                        .arg(Math.min(page.step + 1, page.steps.length)).arg(page.steps.length)
                                    : ""
                                color: Theme.textSecondaryColor
                                font: Theme.labelFont
                            }

                            Image {
                                Layout.alignment: Qt.AlignHCenter
                                visible: page.icon.length > 0 && !page.running
                                source: page.icon.length > 0 ? Theme.emojiToImage(page.icon) : ""
                                sourceSize.width: Theme.scaled(64)
                                sourceSize.height: Theme.scaled(64)
                                Accessible.ignored: true
                            }

                            BusyIndicator {
                                Layout.alignment: Qt.AlignHCenter
                                Layout.preferredWidth: Theme.scaled(56)
                                Layout.preferredHeight: Theme.scaled(56)
                                visible: page.running && page.progress < 0
                                running: visible
                                Accessible.ignored: true
                            }

                            Line {
                                text: page.heading
                                font: Theme.titleFont
                                Accessible.role: Accessible.Heading
                            }

                            Line {
                                id: statusText
                                visible: page.running && text.length > 0
                                text: page.status
                                Accessible.focusable: true
                                onActiveFocusChanged: LiveAnnouncer.readoutFocusChanged(statusText)
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: Theme.scaled(12)
                                visible: page.running && page.progress >= 0
                                radius: height / 2
                                color: Theme.insetBackgroundColor
                                Accessible.role: Accessible.ProgressBar
                                Accessible.name: TranslationManager.translate("procedure.progress", "%1 percent done")
                                    .arg(Math.floor(page.progress * 100))

                                Rectangle {
                                    width: parent.width * Math.min(1, Math.max(0, page.progress))
                                    height: parent.height
                                    radius: height / 2
                                    color: page._accent
                                    Behavior on width { NumberAnimation { duration: 300 } }
                                }
                            }

                            Line {
                                text: page.instructions
                                color: Theme.textSecondaryColor
                            }

                            Repeater {
                                model: page.points

                                ColumnLayout {
                                    id: point
                                    required property var modelData
                                    Layout.fillWidth: true
                                    spacing: Theme.scaled(2)

                                    Line {
                                        text: point.modelData.title ?? ""
                                        font: Theme.subtitleFont
                                        horizontalAlignment: Text.AlignLeft
                                    }

                                    Line {
                                        text: point.modelData.text
                                        horizontalAlignment: Text.AlignLeft
                                    }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                visible: page.readings.length > 0
                                spacing: Theme.spacingMedium

                                Repeater {
                                    // The count, so a new value updates a tile instead of rebuilding all of them.
                                    model: page.readings.length

                                    Rectangle {
                                        id: tile
                                        required property int index
                                        readonly property var reading: page.readings[index] ?? {label: "", value: ""}

                                        Layout.fillWidth: true
                                        Layout.preferredWidth: 1
                                        implicitHeight: tileText.implicitHeight + 2 * Theme.scaled(12)
                                        radius: Theme.scaled(10)
                                        color: Theme.insetBackgroundColor
                                        Accessible.role: Accessible.StaticText
                                        Accessible.name: tile.reading.label + ": " + tile.reading.value

                                        ColumnLayout {
                                            id: tileText
                                            anchors.fill: parent
                                            anchors.margins: Theme.scaled(12)
                                            spacing: 0

                                            Line {
                                                text: tile.reading.label
                                                color: Theme.textSecondaryColor
                                                font: Theme.labelFont
                                                Accessible.ignored: true
                                            }

                                            Line {
                                                text: tile.reading.value
                                                color: tile.reading.color ?? Theme.textColor
                                                font: tile.reading.large ? Theme.timerFont : Theme.valueFont
                                                fontSizeMode: Text.HorizontalFit
                                                minimumPixelSize: Theme.bodyFont.pixelSize
                                                wrapMode: Text.NoWrap
                                                Accessible.ignored: true
                                            }
                                        }
                                    }
                                }
                            }

                            ColumnLayout {
                                id: extra
                                Layout.fillWidth: true
                                spacing: Theme.spacingSmall
                            }
                        }
                    }
                }

                // Outside the scrolling part, so a warning is never out of sight.
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.maximumWidth: Theme.scaled(620)
                    Layout.leftMargin: scroll.gutter
                    Layout.rightMargin: scroll.gutter
                    Layout.alignment: Qt.AlignHCenter
                    visible: page.caution.length + page.notice.length + page.problem.length > 0
                    spacing: Theme.spacingSmall

                    Line {
                        text: page.caution
                        color: Theme.warningColor
                    }

                    Line {
                        text: page.notice
                        color: Theme.warningColor
                    }

                    Line {
                        text: page.problem
                        color: Theme.errorColor
                    }
                }

                // Side by side, or stacked where the longest label would not fit.
                GridLayout {
                    id: actionRow
                    readonly property real _widest: {
                        let widest = 0
                        for (let i = 0; i < visibleChildren.length; i++)
                            widest = Math.max(widest, visibleChildren[i].implicitWidth)
                        return widest
                    }
                    columns: visibleChildren.length * (_widest + columnSpacing) - columnSpacing <= width
                        ? Math.max(1, visibleChildren.length) : 1
                    Layout.fillWidth: true
                    Layout.maximumWidth: Theme.scaled(620)
                    Layout.leftMargin: scroll.gutter
                    Layout.rightMargin: scroll.gutter
                    Layout.alignment: Qt.AlignHCenter
                    columnSpacing: Theme.spacingMedium
                    rowSpacing: Theme.spacingSmall
                    uniformCellWidths: true
                }
            }

            ScrollDownIndicator {
                parent: scroll
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                flickable: scroll.contentItem as Flickable
                step: 0.8
            }
        }
    }

    BottomBar {
        title: page.pageTitle
        onBackClicked: AppShell.dismissRequested()
    }
}
