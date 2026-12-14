import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

// The load, save, try and leave flow the profile editors share, with its dialogs.
// The page owns the draft and the notes field, and refreshes what it derives on loaded().
Item {
    id: session
    anchors.fill: parent

    required property ProfileEditorDraft draft
    required property ExpandableTextArea notesInput
    property string defaultEditorType: ""
    // A profile of another type opens converted to this editor's type.
    property bool convertsType: true
    property string titlePrefix: ""
    property string saveAsDefaultTitle: ""

    property var profile: null
    property string editorEntryType: ""
    property string editorEntryTitle: ""
    property string editorEntryFilename: ""
    property bool editorEntryIsNew: false
    readonly property string editorType: editorEntryType || defaultEditorType
    readonly property bool sourceReadOnly: !!profile && Number(profile.read_only || 0) === 1

    property string sourceRouteFilename: ""
    property string detailRequestId: ""
    property string pendingWriteRequestId: ""
    property string pendingWriteKind: ""
    property string pendingSaveAsTitle: ""
    property string pendingOverwriteRevision: ""
    property bool reopenExitAfterError: false
    property string saveErrorDetail: ""

    signal loaded()

    component DialogCard: Rectangle {
        color: Theme.surfaceColor
        radius: Theme.cardRadius
        border.width: 1
        border.color: Theme.borderColor
    }

    function loadCurrentProfile() {
        if (profile || detailRequestId) return
        sourceRouteFilename = editorEntryFilename
        if (editorEntryIsNew) {
            draft.createNewProfile(editorType, editorEntryTitle
                || TranslationManager.translate("profileEditor.title", "Profile Editor"))
            profile = draft.profile
            loaded()
            return
        }
        detailRequestId = sourceRouteFilename
            ? ProfileService.requestProfileDetail(sourceRouteFilename)
            : ProfileService.requestCurrentProfile()
    }

    function handleProfileDetail(requestId, filename, detail, reason) {
        if (requestId !== detailRequestId) return
        detailRequestId = ""
        if (reason || !detail || !detail.steps) {
            showSaveError(reason || "", false)
            return
        }
        sourceRouteFilename = filename
        const sourceName = detail._sourceFilename || ""
        const revision = detail._sourceRevision || ""
        if (convertsType && detail.editorType !== editorType) {
            draft.createNewProfile(editorType, detail.title
                || TranslationManager.translate("profileEditor.title", "Profile Editor"))
            draft.load(draft.profile, sourceName, revision)
        } else if (!draft.load(detail, sourceName, revision)) {
            showSaveError("invalidProfile", false)
            return
        }
        profile = draft.profile
        loaded()
    }

    // Publishes an in-place edit of profile to the draft (BLE upload waits for exit, see #557).
    function uploadProfile() {
        if (!profile) return
        draft.setProfile(profile)
        profile = draft.profile
    }

    // The notes field commits on editingFinished, which navigation does not fire.
    function flushPendingEdits() {
        Keyboard.commit()
        if (profile && notesInput.text !== (profile.profile_notes || "")) {
            profile.profile_notes = notesInput.text
            uploadProfile()
        }
    }

    function handleBack() {
        flushPendingEdits()
        if (draft.modified) exitDialog.open()
        else AppShell.backRequested()
    }

    function showSaveError(detail, reopenExit) {
        saveErrorDetail = detail
        reopenExitAfterError = reopenExit
        saveErrorDialog.open()
    }

    function beginWrite(kind, title, overwriteRevision) {
        if (!profile || pendingWriteRequestId) return
        flushPendingEdits()
        uploadProfile()
        pendingWriteKind = kind
        pendingSaveAsTitle = title
        pendingWriteRequestId = kind === "try"
            ? ProfileService.tryDraft(sourceRouteFilename, draft.profile, draft.sourceRevision)
            : ProfileService.saveDraft(sourceRouteFilename, draft.profile, draft.sourceRevision,
                                       title, overwriteRevision)
        if (pendingWriteRequestId) return
        pendingWriteKind = ""
        showSaveError(ProfileService.operationError || "", kind !== "saveAs")
    }

    function handleProfileOperation(requestId, success, reason, result) {
        if (requestId !== pendingWriteRequestId) return
        pendingWriteRequestId = ""
        const kind = pendingWriteKind
        pendingWriteKind = ""
        if (!success) {
            if (reason === "alreadyExists" && kind === "saveAs") {
                pendingOverwriteRevision = result ? result.overwriteRevision || "" : ""
                overwriteDialog.open()
                return
            }
            showSaveError(reason || "", kind !== "saveAs")
            return
        }
        if (result && result.detail) {
            sourceRouteFilename = result.filename || sourceRouteFilename
            if (!draft.load(result.detail, result.detail._sourceFilename || "", result.sourceRevision || "")) {
                showSaveError("invalidProfile", false)
                return
            }
            profile = draft.profile
        } else {
            draft.markClean()
        }
        if (kind === "saveAs") saveAsDialog.close()
        pendingOverwriteRevision = ""
        saveErrorDetail = ""
        AppShell.backRequested()
    }

    Connections {
        target: ProfileService
        function onProfileDetailReady(requestId, filename, detail, reason) {
            session.handleProfileDetail(requestId, filename, detail, reason)
        }
        function onOperationCompleted(requestId, operation, filename, success, reason, result) {
            if (operation === "saveDraft" || operation === "tryDraft")
                session.handleProfileOperation(requestId, success, reason, result)
        }
    }

    DecenzaDialog {
        id: saveErrorDialog
        parent: Overlay.overlay
        x: (parent.width - width) / 2
        y: Theme.scaled(80)
        width: Theme.scaled(350)
        modal: true
        padding: 0

        background: DialogCard {}

        contentItem: ColumnLayout {
            spacing: 0

            Text {
                id: saveErrorTitle
                text: TranslationManager.translate("profileEditor.saveError", "Save Failed")
                font: Theme.titleFont
                color: Theme.textColor
                Accessible.ignored: true
                Layout.fillWidth: true
                Layout.topMargin: Theme.scaled(20)
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
            }

            Text {
                id: saveErrorMessage
                text: TranslationManager.translate("profileeditor.dialog.saveerror", "Could not save the profile. Please try again or use Save As with a different name.")
                    + (session.saveErrorDetail ? "\n" + session.saveErrorDetail : "")
                font: Theme.bodyFont
                color: Theme.textSecondaryColor
                wrapMode: Text.Wrap
                Accessible.ignored: true
                Layout.fillWidth: true
                Layout.topMargin: Theme.scaled(10)
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
                Layout.bottomMargin: Theme.scaled(20)
            }

            AccessibleButton {
                id: saveErrorOkButton
                text: TranslationManager.translate("profileEditor.ok", "OK")
                accessibleName: TranslationManager.translate("profileEditor.dismissError", "Dismiss error")
                Layout.fillWidth: true
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
                Layout.bottomMargin: Theme.scaled(20)
                onClicked: saveErrorDialog.close()
            }
        }
        onOpened: {
            saveErrorOkButton.forceActiveFocus()
            if (AccessibilityManager.enabled)
                AccessibilityManager.announce(saveErrorTitle.text + ". " + saveErrorMessage.text)
        }
        onClosed: {
            if (session.reopenExitAfterError && session.draft.modified) {
                session.reopenExitAfterError = false
                exitDialog.open()
            }
        }
    }

    UnsavedChangesDialog {
        id: exitDialog
        itemType: "profile"
        canSave: session.draft.sourceFilename !== "" && !session.sourceReadOnly
        showTry: true
        onLeaveCancelled: AppShell.browserBackCancelled()
        onDiscardClicked: AppShell.backRequested()
        onTryClicked: session.beginWrite("try", "", "")
        onSaveAsClicked: saveAsDialog.open()
        onSaveClicked: session.beginWrite("save", "", "")
    }

    DecenzaDialog {
        id: saveAsDialog
        parent: Overlay.overlay
        x: (parent.width - width) / 2
        y: Theme.scaled(80)
        width: Math.min(parent.width - Theme.scaled(40), Theme.scaled(400))
        modal: true
        padding: 0

        background: DialogCard {}

        contentItem: ColumnLayout {
            spacing: 0

            Text {
                text: TranslationManager.translate("profileEditor.saveProfileAs", "Save Profile As")
                font: Theme.titleFont
                color: Theme.textColor
                Accessible.ignored: true
                Layout.fillWidth: true
                Layout.topMargin: Theme.scaled(20)
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
            }

            Text {
                text: TranslationManager.translate("profileeditor.label.profiletitle", "Profile Title")
                font: Theme.captionFont
                color: Theme.textSecondaryColor
                Accessible.ignored: true
                Layout.fillWidth: true
                Layout.topMargin: Theme.scaled(10)
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
                Layout.topMargin: Theme.scaled(6)
                spacing: Theme.scaled(4)

                Text {
                    text: session.titlePrefix
                    visible: text !== ""
                    font: Theme.bodyFont
                    color: Theme.textSecondaryColor
                    verticalAlignment: Text.AlignVCenter
                    Accessible.ignored: true
                }

                StyledTextField {
                    id: saveAsTitleField
                    Accessible.name: TranslationManager.translate("profileEditor.profileName", "Profile name")
                    Layout.fillWidth: true
                    font: Theme.bodyFont
                    color: Theme.textColor
                    placeholder: TranslationManager.translate("profileEditor.enterProfileName", "Enter profile name")
                    leftPadding: Theme.scaled(12)
                    rightPadding: Theme.scaled(12)
                    topPadding: Theme.scaled(12)
                    bottomPadding: Theme.scaled(12)
                    background: Rectangle {
                        color: Theme.backgroundColor
                        radius: Theme.scaled(4)
                        border.color: saveAsTitleField.activeFocus ? Theme.primaryColor : Theme.textSecondaryColor
                        border.width: 1
                    }
                    onAccepted: saveAsDialog.doSave()
                }
            }

            RowLayout {
                spacing: Theme.scaled(10)
                Layout.fillWidth: true
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
                Layout.topMargin: Theme.scaled(20)
                Layout.bottomMargin: Theme.scaled(20)

                AccessibleButton {
                    text: TranslationManager.translate("profileEditor.cancel", "Cancel")
                    accessibleName: TranslationManager.translate("profileEditor.cancelSave", "Cancel save")
                    Layout.fillWidth: true
                    onClicked: saveAsDialog.close()
                }

                AccessibleButton {
                    text: TranslationManager.translate("profileEditor.save", "Save")
                    accessibleName: TranslationManager.translate("profileEditor.saveProfile", "Save profile")
                    primary: true
                    Layout.fillWidth: true
                    onClicked: saveAsDialog.doSave()
                }
            }
        }

        function doSave() {
            Keyboard.commit()
            const name = saveAsTitleField.text.trim()
            if (!name || session.pendingWriteRequestId) return
            session.beginWrite("saveAs", session.titlePrefix + name, "")
        }

        onOpened: {
            saveAsTitleField.text = session.saveAsDefaultTitle
            saveAsTitleField.forceActiveFocus()
        }
    }

    DecenzaDialog {
        id: overwriteDialog
        parent: Overlay.overlay
        x: (parent.width - width) / 2
        y: Theme.scaled(80)
        width: Math.min(parent.width - Theme.scaled(40), Theme.scaled(400))
        modal: true
        title: TranslationManager.translate("profileEditor.profileExists", "Profile Exists")
        standardButtons: Dialog.NoButton
        background: DialogCard {}
        contentItem: ColumnLayout {
            spacing: Theme.scaled(12)
            Text {
                text: TranslationManager.translate("profileeditor.dialog.overwriteconfirm", "A profile with this name already exists.\nDo you want to overwrite it?")
                font: Theme.bodyFont
                color: Theme.textColor
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            RowLayout {
                Layout.fillWidth: true
                AccessibleButton {
                    text: TranslationManager.translate("profileEditor.no", "No")
                    accessibleName: text
                    Layout.fillWidth: true
                    onClicked: overwriteDialog.close()
                }
                AccessibleButton {
                    text: TranslationManager.translate("profileEditor.yes", "Yes")
                    accessibleName: text
                    destructive: true
                    Layout.fillWidth: true
                    onClicked: {
                        overwriteDialog.close()
                        session.beginWrite("saveAs", session.pendingSaveAsTitle, session.pendingOverwriteRevision)
                    }
                }
            }
        }
    }
}
