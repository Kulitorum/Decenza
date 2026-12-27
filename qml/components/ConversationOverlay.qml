import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import Decenza
import "DateUtils.js" as DateUtils

DecenzaDialog {
    id: overlay

    // Properties set by the parent page
    property string pendingShotSummary: ""
    property int shotId: 0
    property string shotLabel: ""  // e.g. "Feb 15, 14:30"
    property string beverageType: "espresso"
    property string overlayTitle: TranslationManager.translate("conversation.title", "AI Conversation")
    property bool isMistakeShot: false
    readonly property var sessionState: ConversationSession.state
    SharedMarkdownSource {
        id: transcriptContent
        markdown: overlay._transcript
    }
    readonly property bool contextLoading: Boolean(sessionState.contextLoading)
    property string shotDebugLog: ""
    property string _openRequestId: ""
    property string _pendingSendRequestId: ""
    property string _pendingSendText: ""
    property var _pendingIntakeMetadataRequests: ({})
    property var _unconfirmedIntakeMetadataByShot: ({})
    property string _operationError: ""
    property string _transcript: ""
    readonly property bool sendPending: _pendingSendRequestId.length > 0
    // For the host page's beforeunload guard. A sent message stays dirty until
    // its correlated host reply.
    readonly property bool browserHasUnsavedChanges: (
        conversationInput.text.length > 0 || conversationInput.preeditText.length > 0
        || (inputDialog.visible && (inputDialogTextArea.text.length > 0
                                    || inputDialog._pendingMessage.length > 0))
        || sendPending
        || Object.keys(_pendingIntakeMetadataRequests).length > 0
        || Object.keys(_unconfirmedIntakeMetadataByShot).length > 0
        || intakeVisible && (intakeTasteBalance.length > 0
                             || intakeTasteBody.length > 0 || intakeOverall > 0)
    )

    // Tap-only taste intake (add-ai-taste-intake): a first-open gate over the
    // conversation when the preference is on, this shot hasn't been offered it yet,
    // and a taste axis is unfilled.
    property bool intakeVisible: false
    property string intakeTasteBalance: ""
    property string intakeTasteBody: ""
    property int intakeOverall: 0
    property bool intakeShowExtraction: true
    property bool intakeShowBody: true
    property bool intakeShowOverall: true

    // English by design: the advisor's system prompt and dial-in reference are
    // English; the visible chip labels are localized.
    function composeIntakeMessage() {
        var parts = []
        if (intakeTasteBalance === "sour") parts.push("a bit sour")
        else if (intakeTasteBalance === "balanced") parts.push("nicely balanced")
        else if (intakeTasteBalance === "bitter") parts.push("a bit bitter")
        if (intakeTasteBody === "thin") parts.push("thin-bodied")
        else if (intakeTasteBody === "medium") parts.push("medium-bodied")
        else if (intakeTasteBody === "heavy") parts.push("heavy-bodied")

        var tail = " What do you think, and how should I adjust the next shot?"
        if (parts.length > 0) {
            let msg = "Here's how this shot tasted: " + parts.join(", ") + "."
            if (intakeOverall > 0) msg += " I'd rate it " + intakeOverall + "/100."
            return msg + tail
        }
        if (intakeOverall > 0)
            return "I'd rate this shot " + intakeOverall + "/100." + tail
        return "What do you think of this shot, and how should I adjust the next one?"
    }

    // The metadata-update path also syncs the taps to Visualizer.
    function submitIntake() {
        var meta = ({})
        if (intakeTasteBalance.length > 0) meta.tasteBalance = intakeTasteBalance
        if (intakeTasteBody.length > 0) meta.tasteBody = intakeTasteBody
        if (intakeOverall > 0) meta.enjoyment = intakeOverall
        if (overlay.shotId > 0 && Object.keys(meta).length > 0) {
            const requestId = HistoryService.requestUpdateShotMetadata(overlay.shotId, meta)
            if (requestId.length > 0) {
                const pending = Object.assign({}, overlay._pendingIntakeMetadataRequests)
                pending[requestId] = overlay.shotId
                overlay._pendingIntakeMetadataRequests = pending
            } else {
                const unconfirmed = Object.assign({}, overlay._unconfirmedIntakeMetadataByShot)
                unconfirmed[String(overlay.shotId)] = true
                overlay._unconfirmedIntakeMetadataByShot = unconfirmed
            }
        }

        // So the host's slider, chips and per-shot intake gate see the taps now:
        // the overlay only reads the host's shot snapshot.
        overlay.tasteIntakeSubmitted(intakeTasteBalance, intakeTasteBody, intakeOverall)

        // Dismiss only after a successful send: on mobile, where conversationInput is
        // hidden, a refused send would otherwise lose the composed question.
        var msg = composeIntakeMessage()
        conversationInput.text = msg
        if (conversationInput.sendFollowUp())
            overlay.intakeVisible = false
    }

    property bool isMobile: Qt.platform.os === "android" || Qt.platform.os === "ios"

    modal: true
    padding: 0
    closePolicy: Dialog.CloseOnEscape
    browserUnloadDirty: browserHasUnsavedChanges
    background: Rectangle { color: Theme.backgroundColor }
    z: 200

    onOpened: {
        if (conversationInput.enabled && !overlay.isMobile)
            conversationInput.forceActiveFocus(Qt.PopupFocusReason)
        else
            conversationText.forceActiveFocus(Qt.PopupFocusReason)
    }
    onClosed: ConversationSession.request("save")
    on_OperationErrorChanged: {
        if (overlay.visible && overlay._operationError.length > 0)
            AccessibilityManager.announce(operationFailedText.text, true)
    }
    Tr {
        id: operationFailedText
        key: "conversation.operationFailed"
        fallback: "Could not complete the conversation request. Please try again."
        visible: false
    }
    onAboutToShow: {
        conversationFlickable.contentY = Math.max(0,
            conversationFlickable.contentHeight - conversationFlickable.height)
    }

    onVisibleChanged: {
        if (!visible && inputDialog.visible) {
            // Drop any staged Send so inputDialog.onClosed doesn't send it from a
            // conversation the user dismissed.
            inputDialog._pendingMessage = ""
            inputDialog.close()
        }
    }

    function openWithShot(shotData, beanBrand, beanType, profileName, shotId) {
        var bevType = shotData.beverageType || "espresso"
        overlay.pendingShotSummary = ""
        overlay.intakeVisible = false

        var shotTs = shotData.timestamp || 0
        var shotLabel = DateUtils.shotTimeLabel(shotTs, Qt.locale(), Settings.app.use12HourTime)

        overlay.shotId = shotId
        overlay.shotLabel = shotLabel
        overlay.beverageType = bevType
        overlay.shotDebugLog = shotData.debugLog || ""
        overlay._operationError = ""
        // Stored-shot curves stay on the host. Only the review page's unsaved
        // taste edits cross the conversation RPC boundary.
        const shotContext = shotId > 0 ? {
            tasteBalance: shotData.tasteBalance || "",
            tasteBody: shotData.tasteBody || "",
            enjoyment0to100: shotData.enjoyment0to100 || 0
        } : shotData
        overlay._openRequestId = ConversationSession.request("openShot", {
            shot: shotContext,
            shotId: shotId,
            shotLabel: shotLabel
        })
        overlay.showTranscript()
        overlay.open()
    }

    // Continue Chat: the last conversation, about no shot of its own.
    function openMostRecent() {
        overlay._operationError = ""
        overlay._openRequestId = ConversationSession.request("loadMostRecent")
        overlay.showTranscript()
        overlay.open()
    }

    function discardDraft() {
        Keyboard.commit()
        conversationInput.text = ""
        overlay._operationError = ""
    }

    Connections {
        target: ConversationSession
        function onCompleted(requestId, operation, success, result, reason) {
            if ((operation === "openShot" || operation === "loadMostRecent")
                    && requestId === overlay._openRequestId) {
                overlay._openRequestId = ""
                overlay.showTranscript()
                if (!success && reason === "unsupportedBeverage") {
                    unsupportedBeverageDialog.beverageType = overlay.beverageType
                    unsupportedBeverageDialog.open()
                } else if (!success) {
                    // Busy: Continue Chat already shows the chat being answered.
                    if (operation !== "loadMostRecent" || reason !== "busy")
                        overlay._operationError = reason
                } else {
                    conversationFlickable.contentY = Math.max(0,
                        conversationFlickable.contentHeight - conversationFlickable.height)
                    if (ConversationSession.state.tasteIntakeEnabled) {
                        overlay.intakeTasteBalance = ""
                        overlay.intakeTasteBody = ""
                        overlay.intakeOverall = 0
                        overlay.intakeShowExtraction = true
                        overlay.intakeShowBody = true
                        overlay.intakeShowOverall = true
                        overlay.intakeVisible = true
                    } else {
                        overlay.intakeVisible = false
                    }
                }
            } else if (operation === "sendMessage" && requestId === overlay._pendingSendRequestId) {
                overlay._pendingSendRequestId = ""
                if (!success) {
                    overlay._operationError = reason
                    if (conversationInput.text.length === 0 && conversationInput.preeditText.length === 0)
                        conversationInput.text = overlay._pendingSendText
                }
                overlay._pendingSendText = ""
            } else if (operation === "dismissShot" && success) {
                overlay.shotId = 0  // The state that follows names no shot, and hides the banner.
            } else if (operation.endsWith("NextShot")) {
                // An out-of-date offer needs no error: the strip already shows the current one.
                overlay._operationError = success || reason === "offerChanged" ? "" : reason
            } else if (!success && operation !== "state") {
                overlay._operationError = reason
            }
        }
        function onStateChanged() {
            const state = ConversationSession.state
            if (state.shotId === overlay.shotId) {
                overlay.pendingShotSummary = state.pendingShotSummary || ""
                overlay.isMistakeShot = Boolean(state.isMistakeShot)
            }
            overlay.showTranscript()
        }
    }

    Connections {
        target: HistoryService
        function onOperationCompleted(requestId, operation, success, result, reason) {
            if (operation !== "metadata"
                    || overlay._pendingIntakeMetadataRequests[requestId] === undefined)
                return
            const shotId = overlay._pendingIntakeMetadataRequests[requestId]
            const pending = Object.assign({}, overlay._pendingIntakeMetadataRequests)
            delete pending[requestId]
            overlay._pendingIntakeMetadataRequests = pending
            const unconfirmed = Object.assign({}, overlay._unconfirmedIntakeMetadataByShot)
            if (success)
                delete unconfirmed[String(shotId)]
            else {
                unconfirmed[String(shotId)] = true
                overlay._operationError = reason
            }
            overlay._unconfirmedIntakeMetadataByShot = unconfirmed
        }
    }

    // Shows a question at the bottom, and its answer from the question down. The question's
    // place is measured when the answer arrives, by laying out the turns before it.
    function showTranscript() {
        // Until this chat has opened, the state still carries the one opened before it, and
        // a shorter chat drawn after a long one would stay blank (QTBUG-145449).
        const transcript = overlay._openRequestId.length > 0
            ? "" : ConversationSession.state.transcript || ""
        if (transcript === overlay._transcript)
            return
        // The app publishes an answer with busy off.
        const isAnswer = !ConversationSession.busy
            && overlay._transcript.length > 0 && transcript.length > 0
        let questionTop = 0
        if (isAnswer) {
            // The separator AIConversation::getConversationText() puts between turns.
            const question = overlay._transcript.lastIndexOf("\n\n---\n\n")
            if (question > 0) {
                overlay._transcript = overlay._transcript.slice(0, question)
                questionTop = conversationFlickable.contentHeight
            }
        }
        overlay._transcript = transcript
        const bottom = Math.max(0, conversationFlickable.contentHeight - conversationFlickable.height)
        conversationFlickable.contentY = isAnswer ? Math.min(questionTop, bottom) : bottom
    }

    // Stops events passing through to the page below
    MouseArea {
        anchors.fill: parent
        preventStealing: true
    }

    KeyboardAwareContainer {
        id: conversationKeyboardContainer
        anchors.fill: parent
        anchors.topMargin: Theme.pageTopMargin
        anchors.bottomMargin: Theme.bottomBarHeight + _androidKeyboardHeight
        textFields: [conversationInput]

        // On Android, adjustPan can't help because this overlay fills the window.
        // Shrink the container from the bottom so the input row stays above the keyboard.
        property real _androidKeyboardHeight: {
            if (Qt.platform.os !== "android") return 0
            if (!conversationKeyboardContainer.textFieldFocused) return 0
            var kbh = Keyboard.rectangle.height / Screen.devicePixelRatio
            return kbh > 0 ? kbh : overlay.height * 0.45
        }

        Behavior on anchors.bottomMargin {
            NumberAnimation { duration: 250; easing.type: Easing.OutQuad }
        }

        // Main conversation content
        Rectangle {
            anchors.fill: parent
            color: Theme.backgroundColor

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: Theme.standardMargin
                spacing: Theme.spacingSmall

                // Context label + Clear button row at top
                RowLayout {
                    Layout.fillWidth: true

                    Text {
                        visible: (overlay.sessionState.contextLabel || "").length > 0
                        text: overlay.sessionState.contextLabel || ""
                        font.pixelSize: Theme.captionFont.pixelSize
                        color: Theme.textSecondaryColor
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }

                    Item { Layout.fillWidth: true }

                    // Report bad advice button
                    Rectangle {
                        visible: (overlay.sessionState.messageCount || 0) >= 2
                        Layout.preferredWidth: reportText.width + Theme.scaled(16)
                        Layout.preferredHeight: Theme.scaled(32)
                        radius: Theme.scaled(4)
                        color: Theme.warningColor
                        opacity: 0.8

                        Accessible.role: Accessible.Button
                        Accessible.name: TranslationManager.translate("conversation.report.accessible", "Report bad AI advice")
                        Accessible.focusable: true
                        Accessible.onPressAction: reportArea.clicked(null)

                        Text {
                            id: reportText
                            anchors.centerIn: parent
                            text: TranslationManager.translate("conversation.report", "Report")
                            font.pixelSize: Theme.captionFont.pixelSize
                            color: Theme.textOnFill(Theme.warningColor)
                            Accessible.ignored: true
                        }

                        MouseArea {
                            id: reportArea
                            anchors.fill: parent
                            onClicked: {
                                reportArchiveDialog.preferredLabel = ConversationSession.state.contextLabel || ""
                                reportArchiveDialog.open()
                            }
                        }
                    }

                    // Clear conversation button
                    Rectangle {
                        Layout.preferredWidth: clearText.width + Theme.scaled(16)
                        Layout.preferredHeight: Theme.scaled(32)
                        radius: Theme.scaled(4)
                        color: Theme.errorColor
                        opacity: 0.8

                        Accessible.role: Accessible.Button
                        Accessible.name: TranslationManager.translate("conversation.clear.accessible", "Clear conversation")
                        Accessible.focusable: true
                        Accessible.onPressAction: clearArea.clicked(null)

                        Text {
                            id: clearText
                            anchors.centerIn: parent
                            text: TranslationManager.translate("conversation.clear", "Clear")
                            font.pixelSize: Theme.captionFont.pixelSize
                            color: Theme.textOnFill(Theme.errorColor)
                            Accessible.ignored: true
                        }

                        MouseArea {
                            id: clearArea
                            anchors.fill: parent
                            onClicked: {
                                ConversationSession.request("clear")
                                // Without a shot there is nothing to start a new conversation about.
                                // During an answer Clear is refused, and the window says so.
                                if (overlay.shotLabel.length === 0 && !ConversationSession.busy)
                                    overlay.close()
                            }
                        }
                    }

                    // Spacer to avoid overlap with global hide-keyboard button on mobile
                    // (button is scaled(36) wide + standardMargin from edge)
                    Item {
                        visible: overlay.isMobile
                        Layout.preferredWidth: Theme.scaled(52)
                        Layout.preferredHeight: 1
                    }
                }

                Flickable {
                    id: conversationFlickable
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    contentHeight: conversationText.height
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds

                    TextArea {
                        id: conversationText
                        width: parent.width
                        // Markdown -> HTML, THEN emoji: Qt's Markdown importer drops
                        // everything after an inline <img>. See markdownrenderer.h.
                        text: Theme.replaceEmojiWithImg(
                                  transcriptContent.html,
                                  Theme.bodyFont.pixelSize, true)
                        // Not MarkdownText, which would feed the <img> tags to that parser.
                        textFormat: Text.RichText
                        wrapMode: TextEdit.WordWrap
                        readOnly: true
                        selectByMouse: true
                        font: Theme.bodyFont
                        color: Theme.textColor
                        background: null
                        padding: 0

                        Accessible.role: Accessible.EditableText
                        Accessible.name: TranslationManager.translate("conversation.accessible.transcript", "AI conversation transcript")
                        // Stripped so screen readers don't read a literal "<img src=…>".
                        Accessible.description: Theme.toAccessibleText(text)
                        Accessible.focusable: true
                        activeFocusOnTab: true

                        onCursorRectangleChanged: {
                            if (selectedText.length === 0) {
                                selectionScrollTimer.stop()
                                return
                            }
                            var cursorViewY = cursorRectangle.y - conversationFlickable.contentY
                            var margin = Theme.scaled(30)
                            if (cursorViewY > conversationFlickable.height - margin) {
                                selectionScrollTimer.scrollStep = Math.min(Theme.scaled(10), Math.max(2, (cursorViewY - conversationFlickable.height + margin) / 2))
                                if (!selectionScrollTimer.running) selectionScrollTimer.start()
                            } else if (cursorViewY < margin) {
                                selectionScrollTimer.scrollStep = -Math.min(Theme.scaled(10), Math.max(2, (margin - cursorViewY) / 2))
                                if (!selectionScrollTimer.running) selectionScrollTimer.start()
                            } else {
                                selectionScrollTimer.stop()
                            }
                        }

                        onContentHeightChanged: {
                            // The mobile render thread can sleep through property changes
                            // from network replies, so repaint on every layout pass.
                            conversationText.update()
                            conversationFlickable.update()
                        }
                    }

                    Timer {
                        id: selectionScrollTimer
                        property real scrollStep: 0
                        interval: 30
                        repeat: true
                        onTriggered: {
                            if (conversationText.selectedText.length === 0) { stop(); return }
                            var newY = conversationFlickable.contentY + scrollStep
                            newY = Math.max(0, Math.min(newY, conversationFlickable.contentHeight - conversationFlickable.height))
                            if (newY === conversationFlickable.contentY) { stop(); return }
                            conversationFlickable.contentY = newY
                        }
                    }
                }

                // Loading indicator
                RowLayout {
                    visible: ConversationSession.busy
                    Layout.fillWidth: true

                    BusyIndicator {
                        running: true
                        Layout.preferredWidth: Theme.scaled(24)
                        Layout.preferredHeight: Theme.scaled(24)
                        palette.dark: Theme.primaryColor
                    }

                    Text {
                        text: TranslationManager.translate("conversation.thinking", "Thinking...")
                        font: Theme.bodyFont
                        color: Theme.textSecondaryColor
                    }
                }

                // Error, with Retry when the failed turn can be re-sent
                Rectangle {
                    id: errorBox
                    readonly property string _error: overlay.sessionState.errorMessage || overlay._operationError
                    visible: (_error.length > 0) && !ConversationSession.busy
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.max(Theme.scaled(36), errorText.implicitHeight + Theme.scaled(8))
                    radius: Theme.scaled(4)
                    color: Qt.rgba(Theme.errorColor.r, Theme.errorColor.g, Theme.errorColor.b, 0.15)
                    border.color: Theme.errorColor
                    border.width: 1

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: Theme.scaled(10)
                        anchors.rightMargin: Theme.scaled(6)
                        spacing: Theme.scaled(8)

                        Text {
                            id: errorText
                            Layout.fillWidth: true
                            text: overlay.sessionState.errorMessage ||
                                (overlay._operationError.length > 0 ? operationFailedText.text : "")
                            font.pixelSize: Theme.smallFont.pixelSize
                            color: Theme.errorColor
                            wrapMode: Text.WordWrap
                            maximumLineCount: 6
                            elide: Text.ElideRight
                            verticalAlignment: Text.AlignVCenter
                        }

                        // Re-sends the preserved failed turn.
                        Rectangle {
                            id: retryButton
                            visible: Boolean(overlay.sessionState.canRetry)
                            Layout.preferredWidth: Theme.scaled(64)
                            Layout.preferredHeight: Theme.scaled(28)
                            radius: Theme.scaled(6)
                            color: Theme.errorColor
                            border.width: 0

                            Accessible.role: Accessible.Button
                            Accessible.name: TranslationManager.translate("conversation.retry.accessible", "Retry sending message")
                            Accessible.focusable: true
                            Accessible.onPressAction: retryArea.clicked(null)

                            Text {
                                anchors.centerIn: parent
                                text: TranslationManager.translate("conversation.retry", "Retry")
                                font: Theme.bodyFont
                                color: Theme.textOnFill(Theme.errorColor)
                                Accessible.ignored: true
                            }

                            MouseArea {
                                id: retryArea
                                anchors.fill: parent
                                enabled: retryButton.visible
                                onClicked: {
                                    ConversationSession.request("retry")
                                }
                            }
                        }
                    }
                }

                // Mistake shot notice
                Rectangle {
                    visible: overlay.visible &&
                             overlay.pendingShotSummary.length === 0 &&
                             overlay.isMistakeShot
                    Layout.fillWidth: true
                    Layout.preferredHeight: Theme.scaled(28)
                    radius: Theme.scaled(4)
                    color: Qt.rgba(Theme.warningColor.r, Theme.warningColor.g, Theme.warningColor.b, 0.15)
                    border.color: Theme.warningColor
                    border.width: 1

                    Text {
                        anchors.centerIn: parent
                        text: TranslationManager.translate("conversation.mistakeshot",
                            "Shot excluded \u2014 too short or too little yield to be useful for dial-in")
                        font.pixelSize: Theme.smallFont.pixelSize
                        color: Theme.warningColor
                    }
                }

                // Shot data attached indicator
                Rectangle {
                    visible: overlay.pendingShotSummary.length > 0
                    Layout.fillWidth: true
                    Layout.preferredHeight: Theme.scaled(28)
                    radius: Theme.scaled(4)
                    color: Qt.rgba(Theme.primaryColor.r, Theme.primaryColor.g, Theme.primaryColor.b, 0.15)
                    border.color: Theme.primaryColor
                    border.width: 1

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: Theme.scaled(8)
                        anchors.rightMargin: Theme.scaled(8)
                        spacing: Theme.scaled(6)

                        Image {
                            source: Theme.emojiToImage("\uD83D\uDCCA")
                            sourceSize.width: Theme.scaled(12)
                            sourceSize.height: Theme.scaled(12)
                            Layout.preferredWidth: Theme.scaled(12)
                            Layout.preferredHeight: Theme.scaled(12)
                        }

                        Text {
                            text: TranslationManager.translate("conversation.shotattached", "Shot data will be included with your message")
                            font.pixelSize: Theme.smallFont.pixelSize
                            color: Theme.primaryTextColor
                            Layout.fillWidth: true
                        }

                        Item {
                            Layout.preferredWidth: Theme.scaled(16)
                            Layout.preferredHeight: Theme.scaled(16)

                            ColoredIcon {
                                anchors.centerIn: parent
                                source: "qrc:/icons/cross.svg"
                                iconWidth: Theme.scaled(10)
                                iconHeight: Theme.scaled(10)
                                iconColor: Theme.textSecondaryColor
                            }

                            Accessible.role: Accessible.Button
                            Accessible.name: TranslationManager.translate("conversation.dismissshot.accessible", "Remove shot data")
                            Accessible.focusable: true
                            Accessible.onPressAction: dismissShotArea.clicked(null)

                            MouseArea {
                                id: dismissShotArea
                                anchors.fill: parent
                                anchors.margins: -Theme.scaled(4)
                                onClicked: ConversationSession.request("dismissShot")
                            }
                        }
                    }
                }

                NextShotStrip {
                    Layout.fillWidth: true
                    chat: conversationFlickable
                }

                RowLayout {
                    id: inputRow
                    Layout.fillWidth: true
                    spacing: Theme.spacingSmall

                    property bool canSend: ConversationSession.ready &&
                                           !ConversationSession.busy &&
                                           !overlay.contextLoading && !overlay.sendPending
                    property string inputPlaceholder: overlay.pendingShotSummary.length > 0
                                     ? TranslationManager.translate("conversation.placeholder.withshot", "Ask about this shot...")
                                     : TranslationManager.translate("conversation.placeholder", "Ask a follow-up question...")

                    // Holds the send logic; hidden on mobile, where inputDialog is used.
                    StyledTextField {
                        id: conversationInput
                        Layout.fillWidth: true
                        visible: !overlay.isMobile
                        placeholder: parent.inputPlaceholder
                        enabled: parent.canSend

                        Keys.onReturnPressed: sendFollowUp()
                        Keys.onEnterPressed: sendFollowUp()

                        // False on a refused send, so submitIntake keeps its UI.
                        function sendFollowUp() {
                            Keyboard.commit()
                            if (text.trim().length === 0 || !inputRow.canSend)
                                return false
                            overlay._operationError = ""
                            overlay._pendingSendText = text
                            overlay._pendingSendRequestId = ConversationSession.request(
                                "sendMessage", { text: text })
                            text = ""
                            conversationInput.focus = false
                            Keyboard.hide()
                            return overlay._pendingSendRequestId.length > 0
                        }
                    }

                    // Mobile: opens inputDialog
                    Rectangle {
                        id: mobileInputButton
                        Layout.fillWidth: true
                        Layout.preferredHeight: Theme.scaled(44)
                        radius: Theme.scaled(6)
                        color: Theme.surfaceColor
                        border.color: Theme.borderColor
                        border.width: 1
                        visible: overlay.isMobile
                        opacity: inputTapArea.enabled ? 1.0 : 0.5
                        Accessible.ignored: true

                        Text {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.leftMargin: Theme.scaled(12)
                            anchors.rightMargin: Theme.scaled(12)
                            anchors.verticalCenter: parent.verticalCenter
                            text: conversationInput.text || inputRow.inputPlaceholder
                            textFormat: Text.PlainText
                            maximumLineCount: 1
                            elide: Text.ElideRight
                            font: Theme.bodyFont
                            color: conversationInput.text.length > 0 ? Theme.textColor : Theme.textSecondaryColor
                            Accessible.ignored: true
                        }

                        AccessibleMouseArea {
                            id: inputTapArea
                            anchors.fill: parent
                            accessibleName: TranslationManager.translate("conversation.input.accessible", "Type a message")
                            Accessible.description: conversationInput.text
                            accessibleItem: mobileInputButton
                            enabled: inputRow.canSend
                            onAccessibleClicked: {
                                inputDialogTextArea.text = conversationInput.text
                                inputDialog.open()
                                // Focus waits for inputDialog.onOpened to avoid a keyboard flash.
                            }
                        }
                    }

                    // Desktop: inline send button
                    Rectangle {
                        Layout.preferredWidth: Theme.scaled(60)
                        Layout.preferredHeight: Theme.scaled(44)
                        radius: Theme.scaled(6)
                        color: conversationInput.text.length > 0 ? Theme.primaryColor : Theme.surfaceColor
                        border.color: Theme.borderColor
                        border.width: conversationInput.text.length > 0 ? 0 : 1
                        visible: !overlay.isMobile

                        Accessible.role: Accessible.Button
                        Accessible.name: TranslationManager.translate("conversation.send.accessible", "Send message")
                        Accessible.focusable: true
                        Accessible.onPressAction: sendArea.clicked(null)

                        Text {
                            anchors.centerIn: parent
                            text: TranslationManager.translate("conversation.send", "Send")
                            font: Theme.bodyFont
                            color: conversationInput.text.length > 0 ? Theme.primaryContentColor : Theme.textSecondaryColor
                            Accessible.ignored: true
                        }

                        MouseArea {
                            id: sendArea
                            anchors.fill: parent
                            enabled: conversationInput.text.length > 0 && inputRow.canSend
                            onClicked: conversationInput.sendFollowUp()
                        }
                    }
                }
            }
        }
    }

    // Taste intake layer (add-ai-taste-intake). z:50 sits above the z:0 BottomBar,
    // so the bottomMargin, not declaration order, keeps Back tappable.
    Rectangle {
        id: intakeLayer
        visible: overlay.intakeVisible
        anchors.fill: parent
        anchors.topMargin: Theme.pageTopMargin
        anchors.bottomMargin: Theme.bottomBarHeight
        color: Theme.backgroundColor
        z: 50

        // Swallow taps so nothing behind the layer reacts.
        MouseArea { anchors.fill: parent }

        Tr { id: trIntakeTitle; key: "tasteIntake.title"; fallback: "How did this shot taste?"; visible: false }
        Tr { id: trIntakeSubtitle; key: "tasteIntake.subtitle"; fallback: "Tap what fits — or just ask."; visible: false }
        Tr { id: trIntakeSkip; key: "tasteIntake.skip"; fallback: "Skip"; visible: false }
        Tr { id: trIntakeAsk; key: "tasteIntake.ask"; fallback: "Ask"; visible: false }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: Theme.standardMargin
            spacing: Theme.spacingMedium

            Text {
                text: trIntakeTitle.text
                font: Theme.titleFont
                color: Theme.textColor
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                Accessible.role: Accessible.StaticText
                Accessible.name: trIntakeTitle.text
            }
            Text {
                text: trIntakeSubtitle.text
                font.pixelSize: Theme.captionFont.pixelSize
                color: Theme.textSecondaryColor
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                Accessible.ignored: true
            }

            TastePicker {
                id: intakePicker
                Layout.fillWidth: true
                Layout.topMargin: Theme.spacingSmall
                showExtraction: overlay.intakeShowExtraction
                showBody: overlay.intakeShowBody
                showOverall: overlay.intakeShowOverall
                tasteBalance: overlay.intakeTasteBalance
                tasteBody: overlay.intakeTasteBody
                overall: overlay.intakeOverall
                onTasteBalanceModified: function(value) { overlay.intakeTasteBalance = value }
                onTasteBodyModified: function(value) { overlay.intakeTasteBody = value }
                onOverallModified: function(value) { overlay.intakeOverall = value }
            }

            Item { Layout.fillHeight: true }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingMedium

                AccessibleButton {
                    text: trIntakeSkip.text
                    accessibleName: trIntakeSkip.text
                    accessibleDescription: TranslationManager.translate("tasteIntake.skip.desc", "Skip and type your own question")
                    onClicked: overlay.intakeVisible = false
                }
                Item { Layout.fillWidth: true }
                AccessibleButton {
                    text: trIntakeAsk.text
                    accessibleName: trIntakeAsk.text
                    primary: true
                    icon.source: "qrc:/icons/sparkle.svg"
                    // Waits for the context load and an idle conversation.
                    enabled: inputRow.canSend
                    onClicked: overlay.submitIntake()
                }
            }
        }
    }

    // Fullscreen input dialog for mobile: avoids the keyboard thrashing the conversation layout.
    DecenzaDialog {
        id: inputDialog
        parent: Overlay.overlay
        modal: true
        padding: 0
        closePolicy: Dialog.CloseOnEscape
        browserUnloadDirty: visible
            && (inputDialogTextArea.text.length > 0 || _pendingMessage.length > 0)
        onOpened: inputDialogTextArea.forceActiveFocus()

        // Send stages the message; onClosed sends it once the dialog and keyboard
        // are gone. Sending during the close transition leaves the mobile render
        // thread in a stale paint: the response flashes, then vanishes until a tap.
        property string _pendingMessage: ""
        onClosed: {
            if (_pendingMessage.length === 0) {
                conversationInput.text = inputDialogTextArea.text  // Back keeps the draft.
                return
            }
            conversationInput.text = _pendingMessage
            _pendingMessage = ""
            conversationInput.sendFollowUp()
        }

        // iOS shrinks above the keyboard; Android uses adjustPan, so stays full height.
        property real keyboardHeight: {
            if (!inputDialogTextArea.activeFocus) return 0
            var kbh = Keyboard.rectangle.height
            return kbh > 0 ? kbh : parent.height * 0.45
        }

        width: parent.width
        height: {
            if (Qt.platform.os === "android") return parent.height
            if (keyboardHeight > 0) return parent.height - keyboardHeight
            return parent.height
        }
        x: 0
        y: 0

        background: Rectangle {
            color: Theme.surfaceColor
        }

        contentItem: ColumnLayout {
            spacing: 0

            // Header with Cancel and Send
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: Theme.scaled(44)

                AccessibleButton {
                    anchors.left: parent.left
                    anchors.leftMargin: Theme.scaled(8)
                    anchors.verticalCenter: parent.verticalCenter
                    text: TranslationManager.translate("common.cancel", "Cancel")
                    accessibleName: TranslationManager.translate("common.cancel", "Cancel")
                    onClicked: {
                        inputDialogTextArea.text = ""
                        inputDialog.close()
                    }
                }

                Text {
                    anchors.centerIn: parent
                    text: TranslationManager.translate("conversation.input.title", "Message")
                    font: Theme.subtitleFont
                    color: Theme.textColor
                    Accessible.ignored: true
                }

                AccessibleButton {
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.scaled(8)
                    anchors.verticalCenter: parent.verticalCenter
                    text: TranslationManager.translate("conversation.send", "Send")
                    accessibleName: TranslationManager.translate("conversation.send.accessible", "Send message")
                    primary: true
                    enabled: inputDialogTextArea.text.length > 0 && inputRow.canSend
                    onClicked: {
                        Keyboard.commit()
                        inputDialog._pendingMessage = inputDialogTextArea.text
                        inputDialog.close()
                    }
                }

                Rectangle {
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: 1
                    color: Theme.borderColor
                }
            }

            // Large text editing area
            ScrollView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.margins: Theme.scaled(12)
                contentWidth: availableWidth
                ScrollBar.vertical.policy: ScrollBar.AsNeeded

                TextArea {
                    id: inputDialogTextArea
                    font: Theme.bodyFont
                    color: Theme.textColor
                    wrapMode: TextArea.Wrap
                    leftPadding: Theme.scaled(8)
                    rightPadding: Theme.scaled(8)
                    topPadding: Theme.scaled(8)
                    bottomPadding: Theme.scaled(8)
                    background: Rectangle {
                        color: Theme.backgroundColor
                        radius: Theme.scaled(4)
                    }

                    Accessible.role: Accessible.EditableText
                    Accessible.name: TranslationManager.translate("conversation.input.accessible", "Type a message")
                    Accessible.description: text
                    Accessible.focusable: true
                }
            }
        }
    }

    BottomBar {
        id: conversationBottomBar
        title: overlay.overlayTitle
        showBackButton: true
        onBackClicked: {
            overlay.close()
        }
    }

    // The overlay has already saved the axes, so the host (PostShotReviewPage)
    // advances its baseline rather than re-saving. "" / 0 means not tapped.
    signal tasteIntakeSubmitted(string tasteBalance, string tasteBody, int overall)

    // Report bad advice: the saved conversation, with Get Help to file it
    ConversationArchiveDialog { id: reportArchiveDialog }

    DecenzaDialog {
        id: unsupportedBeverageDialog
        property string beverageType: ""
        title: TranslationManager.translate("shotdetail.unsupportedbeverage.title", "AI Not Available")
        anchors.centerIn: parent
        width: Math.min(parent.width * 0.85, Theme.scaled(400))
        padding: Theme.scaled(16)
        modal: true

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
        }

        contentItem: ColumnLayout {
            spacing: Theme.scaled(12)

            Text {
                Accessible.ignored: true
                text: TranslationManager.translate("shotdetail.unsupportedbeverage.message",
                    "AI analysis isn't available for %1 profiles yet \u2014 only espresso and filter are supported for now. Sorry about that!").arg(unsupportedBeverageDialog.beverageType)
                font: Theme.bodyFont
                color: Theme.textColor
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }

            AccessibleButton {
                text: TranslationManager.translate("common.ok", "OK")
                accessibleName: TranslationManager.translate("common.ok", "OK")
                Layout.alignment: Qt.AlignRight
                onClicked: unsupportedBeverageDialog.close()
            }
        }
    }
}
