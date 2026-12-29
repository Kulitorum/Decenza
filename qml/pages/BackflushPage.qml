pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import QtQuick.Layouts
import Decenza

// The cleaning steps on one page. While it is open the machine holds the cleaning profile, so each
// run is an ordinary shot on the Espresso page that comes back here.
T.Page {
    id: page

    objectName: "backflushPage"
    readonly property string pageTitle: TranslationManager.translate("backflush.title", "Backflush")

    readonly property var backflush: MaintenanceService.snapshot
    readonly property int runsDone: backflush.backflushRunsDone
    readonly property bool finished: runsDone >= 2
    readonly property bool canStart: backflush.canStartFromApp === true
    // At the machine's own controls the user has to know when the cleaning profile is there.
    readonly property string waiting: {
        if (finished) return ""
        if (!backflush.connected && !backflush.simulationMode)
            return TranslationManager.translate("machineProcedure.disconnected", "The machine is not connected.")
        if (MachineState.phase === MachineState.Phase.Sleep)
            return TranslationManager.translate("machineProcedure.asleep", "The machine is asleep. Wake it first.")
        if (begun && !backflush.backflushOnMachine)
            return TranslationManager.translate("backflush.replaced",
                "A recipe or profile was chosen, so the machine no longer has the cleaning profile. Open this page again to go on.")
        if (!backflush.backflushReady)
            return TranslationManager.translate("backflush.sending", "Sending the cleaning profile to the machine. Do not start yet.")
        if (!MachineState.isReady)
            return TranslationManager.translate("machineProcedure.heating", "The machine is heating. Wait until it is ready.")
        return ""
    }

    readonly property var steps: [
        {title: TranslationManager.translate("backflush.step.clean", "1. Clean with detergent"),
         text: TranslationManager.translate("backflush.step.clean.text",
             "Put 3 g (half a teaspoon) of espresso machine detergent in a blind basket. Lock the portafilter in and run the cleaning. It takes about two and a half minutes.")},
        {title: TranslationManager.translate("backflush.step.rinse", "2. Rinse"),
         text: TranslationManager.translate("backflush.step.rinse.text",
             "Take the portafilter out and flush until the water is clear. Rinse the basket, lock it in again without detergent, and run the cleaning again.")},
        {title: TranslationManager.translate("backflush.step.flush", "3. Last flush"),
         text: TranslationManager.translate("backflush.step.flush.text",
             "Take the portafilter out and flush for 20 seconds.")}
    ]

    // The host ends a backflush when the machine sleeps, disconnects or steams, so being back here
    // with the machine idle starts it again.
    readonly property bool idleHere: MaintenanceService.ready && StackView.status === StackView.Active
        && (backflush.phaseIsIdle || backflush.phaseIsHeating || backflush.phaseIsReady)
    property bool begun: false
    property string error: ""

    onIdleHereChanged: {
        if (idleHere && (!begun || (!finished && !backflush.backflushOnMachine)))
            submit("beginBackflush")
    }
    StackView.onActivated: page.forceActiveFocus()
    StackView.onRemoved: MaintenanceService.execute("finishBackflush")

    function submit(operation: string): void {
        error = ""
        MaintenanceService.execute(operation)
    }

    Connections {
        target: MaintenanceService
        function onOperationCompleted(requestId, operation, success, result, reason, revision) {
            if (operation === "beginBackflush")
                page.begun = success
            else if (!success && (operation === "runBackflush" || operation === "flushBackflush"))
                page.error = TranslationManager.translate("backflush.notStarted",
                    "The machine was not ready. Wait a moment, then try again.")
        }
    }

    background: ThemedPageBackground {}
    focus: true

    ScrollView {
        anchors.fill: parent
        anchors.margins: Theme.standardMargin
        anchors.topMargin: Theme.pageTopMargin
        anchors.bottomMargin: Theme.scaled(80)
        rightPadding: effectiveScrollBarWidth
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            width: parent.width
            spacing: Theme.scaled(12)

            Repeater {
                model: page.steps

                Rectangle {
                    id: step
                    required property var modelData
                    required property int index
                    readonly property bool current: index === page.runsDone
                    readonly property bool done: index < page.runsDone

                    Layout.fillWidth: true
                    Layout.maximumWidth: Theme.scaled(600)
                    Layout.alignment: Qt.AlignHCenter
                    implicitHeight: stepText.implicitHeight + 2 * Theme.scaled(12)
                    color: Theme.cardBackgroundColor
                    radius: Theme.cardRadius
                    border.width: current ? Theme.scaled(2) : 0
                    border.color: Theme.primaryColor

                    ColumnLayout {
                        id: stepText
                        anchors.fill: parent
                        anchors.margins: Theme.scaled(12)
                        spacing: Theme.scaled(4)

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.scaled(8)

                            Text {
                                Layout.fillWidth: true
                                text: step.modelData.title
                                color: Theme.textColor
                                font: Theme.subtitleFont
                                wrapMode: Text.WordWrap
                                Accessible.role: Accessible.Heading
                                Accessible.name: step.done
                                    ? text + ". " + TranslationManager.translate("backflush.stepDone", "Done") : text
                            }

                            Image {
                                visible: step.done
                                source: Theme.emojiToImage("✅")
                                sourceSize.width: Theme.scaled(20)
                                sourceSize.height: Theme.scaled(20)
                                Accessible.ignored: true
                            }
                        }

                        Text {
                            Layout.fillWidth: true
                            text: step.modelData.text
                            color: Theme.textSecondaryColor
                            font: Theme.bodyFont
                            wrapMode: Text.WordWrap
                            Accessible.role: Accessible.StaticText
                            Accessible.name: text
                        }
                    }
                }
            }

            Text {
                Layout.fillWidth: true
                Layout.maximumWidth: Theme.scaled(600)
                Layout.alignment: Qt.AlignHCenter
                visible: !MachineControlService.appCanStart
                text: TranslationManager.translate("backflush.groupHead",
                    "Start the cleaning with the espresso button on the group head, and flush with its flush button.")
                color: Theme.textColor
                font: Theme.bodyFont
                wrapMode: Text.WordWrap
                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }

            Text {
                Layout.fillWidth: true
                Layout.maximumWidth: Theme.scaled(600)
                Layout.alignment: Qt.AlignHCenter
                visible: text.length > 0
                text: page.error || page.waiting
                color: page.error ? Theme.errorColor : Theme.warningColor
                font: Theme.bodyFont
                wrapMode: Text.WordWrap
                Accessible.role: Accessible.StaticText
                Accessible.name: text
                onTextChanged: if (text.length > 0) AccessibilityManager.announce(text)
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.maximumWidth: Theme.scaled(600)
                Layout.alignment: Qt.AlignHCenter
                spacing: Theme.scaled(12)

                AccessibleButton {
                    Layout.fillWidth: true
                    visible: MachineControlService.appCanStart && !page.finished
                    primary: true
                    enabled: page.canStart && page.waiting.length === 0
                    text: TranslationManager.translate("backflush.run", "Run cleaning")
                    accessibleName: text
                    onClicked: page.submit("runBackflush")
                }

                AccessibleButton {
                    Layout.fillWidth: true
                    visible: MachineControlService.appCanStart
                    primary: page.finished
                    enabled: page.canStart
                    text: TranslationManager.translate("backflush.flush", "Flush")
                    accessibleName: text
                    onClicked: page.submit("flushBackflush")
                }

                AccessibleButton {
                    Layout.fillWidth: true
                    text: TranslationManager.translate("common.button.done", "Done")
                    accessibleName: text
                    onClicked: AppShell.dismissRequested()
                }
            }
        }
    }

    BottomBar {
        title: page.pageTitle
        onBackClicked: AppShell.dismissRequested()
    }
}
