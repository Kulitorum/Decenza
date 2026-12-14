import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Effects
import Decenza

Rectangle {
    id: root

    property string text: ""
    property string placeholderText: ""
    required property string accessibleName
    property int inlineHeight: Theme.scaled(80)
    property font textFont: Theme.labelFont
    property font dialogFont: Theme.bodyFont
    property bool readOnly: false
    property bool fitContent: false   // shrink to fit text, up to inlineHeight
    property alias textField: inlineTextArea
    property bool inlineEditing: false

    color: Theme.surfaceColor
    radius: Theme.cardRadius
    clip: true

    Layout.fillWidth: true
    Layout.preferredHeight: fitContent && !inlineScrollView.visible
        ? Math.min(inlineHeight, Math.max(Theme.scaled(36), displayText.contentHeight + Theme.scaled(24)))
        : inlineHeight

    // Mobile edits only in the fullscreen dialog: a small inline field under the keyboard is unusable.
    property bool isMobile: Qt.platform.os === "android" || Qt.platform.os === "ios"

    // On inline blur or dialog Save
    signal editingFinished()

    // On mobile the TapHandlers are the only way in and are not accessible, so the container
    // is the button. On desktop the inline TextArea carries its own accessibility.
    Accessible.role: (isMobile && !readOnly) ? Accessible.Button : Accessible.NoRole
    Accessible.name: root.accessibleName
    Accessible.focusable: isMobile && !readOnly
    Accessible.onPressAction: { if (isMobile && !readOnly) root.openEditorDialog() }

    function openEditorDialog() {
        dialogTextArea.text = root.text
        expandDialog.open()
        dialogTextArea.forceActiveFocus()
        if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled) {
            AccessibilityManager.announce(TranslationManager.translate("expandableText.accessible.expandedEditor", "%1 expanded editor").arg(root.accessibleName))
        }
    }

    function openInlineEditor() {
        // Clear the focus retained by the hidden focus scope before showing it.
        inlineTextArea.focus = false
        inlineEditing = true
        inlineTextArea.forceActiveFocus()
    }

    function formatTextWithLinks(plainText) {
        if (!plainText) return ""
        // Match before escaping, or a URL with & is truncated
        var urlRegex = /https?:\/\/[^\s<>"']+/g
        var lastIndex = 0
        var result = ""
        var match
        while ((match = urlRegex.exec(plainText)) !== null) {
            result += Theme.escapeHtml(plainText.substring(lastIndex, match.index))
            let url = match[0].replace(/[.,;:!?\])}]+$/, '')  // trim trailing punctuation
            // No style="color:": StyledText ignores it; displayText.linkColor sets it.
            result += '<a href="' + url + '">' + Theme.escapeHtml(url) + '</a>'
            lastIndex = match.index + url.length
            urlRegex.lastIndex = lastIndex
        }
        result += Theme.escapeHtml(plainText.substring(lastIndex))
        return result.replace(/\n/g, "<br>")
    }

    Text {
        id: displayText
        anchors.fill: parent
        anchors.margins: Theme.scaled(6)
        leftPadding: Theme.scaled(8)
        rightPadding: root.isMobile ? Theme.scaled(8) : Theme.scaled(24) // room for expand button on desktop
        topPadding: Theme.scaled(4)
        bottomPadding: Theme.scaled(4)
        text: Theme.replaceEmojiWithImg(root.formatTextWithLinks(root.text), root.textFont.pixelSize, true)  // already escaped
        textFormat: Text.StyledText
        font: root.textFont
        color: Theme.textColor
        linkColor: Theme.primaryColor
        wrapMode: Text.Wrap
        elide: Text.ElideRight
        clip: true
        visible: !inlineScrollView.visible && root.text.length > 0

        onLinkActivated: function(link) {
            Qt.openUrlExternally(link)
        }

        HoverHandler {
            cursorShape: parent.hoveredLink ? Qt.PointingHandCursor : Qt.ArrowCursor
        }

        TapHandler {
            onTapped: {
                if (!root.readOnly) {
                    if (root.isMobile)
                        root.openEditorDialog()
                    else
                        root.openInlineEditor()
                }
            }
        }
    }

    // Placeholder
    Text {
        anchors.fill: parent
        anchors.margins: Theme.scaled(6)
        leftPadding: Theme.scaled(8)
        topPadding: Theme.scaled(4)
        text: root.placeholderText
        font: root.textFont
        color: Theme.textSecondaryColor
        visible: root.text.length === 0 && !inlineScrollView.visible

        TapHandler {
            onTapped: {
                if (!root.readOnly) {
                    if (root.isMobile)
                        root.openEditorDialog()
                    else
                        root.openInlineEditor()
                }
            }
        }
    }

    ScrollView {
        id: inlineScrollView
        anchors.fill: parent
        anchors.margins: Theme.scaled(6)
        contentWidth: availableWidth
        ScrollBar.vertical.policy: ScrollBar.AsNeeded
        visible: root.inlineEditing

        TextArea {
            id: inlineTextArea
            text: root.text
            font: root.textFont
            color: Theme.textColor
            wrapMode: TextArea.Wrap
            readOnly: root.readOnly || root.isMobile
            enabled: !root.isMobile  // no focus on mobile: avoids an adjustPan flash before the dialog opens
            leftPadding: Theme.scaled(8)
            rightPadding: root.isMobile ? Theme.scaled(8) : Theme.scaled(24) // room for expand button on desktop
            topPadding: Theme.scaled(4)
            bottomPadding: Theme.scaled(4)
            background: Rectangle { color: "transparent" }

            Accessible.role: Accessible.EditableText
            Accessible.name: root.accessibleName
            Accessible.description: text
            Accessible.focusable: !root.isMobile

            onTextChanged: {
                if (root.text !== text) {
                    root.text = text
                }
            }

            onActiveFocusChanged: {
                if (!activeFocus) {
                    root.inlineEditing = false
                    root.editingFinished()
                }
            }
        }
    }

    onTextChanged: {
        if (inlineTextArea.text !== text) {
            inlineTextArea.text = text
        }
    }

    Rectangle {
        id: expandButton
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.topMargin: Theme.scaled(4)
        anchors.rightMargin: Theme.scaled(4)
        width: Theme.scaled(28)
        height: Theme.scaled(28)
        radius: Theme.scaled(4)
        color: expandArea.pressed ? Qt.darker(Theme.surfaceColor, 1.3) : Qt.lighter(Theme.surfaceColor, 1.3)
        visible: !root.isMobile && (root.text.length > 0 || !root.readOnly)
        z: 10

        Accessible.role: Accessible.Button
        Accessible.name: root.readOnly
            ? TranslationManager.translate("expandableText.accessible.viewFullText", "View full text")
            : TranslationManager.translate("expandableText.accessible.expandEditor", "Expand editor")
        Accessible.focusable: true
        Accessible.onPressAction: expandArea.clicked(null)

        Image {
            anchors.centerIn: parent
            width: Theme.scaled(16)
            height: Theme.scaled(16)
            source: "qrc:/icons/edit.svg"
            sourceSize: Qt.size(width, height)
            opacity: 0.8
            Accessible.ignored: true

            layer.enabled: true
            layer.smooth: true
            layer.effect: MultiEffect {
                colorization: 1.0
                colorizationColor: Theme.textSecondaryColor
            }
        }

        MouseArea {
            id: expandArea
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: root.openEditorDialog()
        }
    }

    DecenzaDialog {
        id: expandDialog
        parent: Overlay.overlay
        modal: true
        padding: 0
        closePolicy: Dialog.CloseOnEscape

        // Proxy for keyboard visibility
        property bool keyboardActive: dialogTextArea.activeFocus
        property real keyboardHeight: {
            if (!keyboardActive || !root.isMobile) return 0
            var kbh = Keyboard.rectangle.height
            if (kbh > 0) return kbh
            return parent.height * 0.45
        }

        width: root.isMobile ? parent.width : Math.min(parent.width * 0.85, Theme.scaled(600))
        height: {
            if (root.isMobile) {
                // Android's adjustPan already shifts the window; subtracting the keyboard double-shifts.
                if (Qt.platform.os === "android")
                    return parent.height
                // iOS has no adjustPan
                if (keyboardHeight > 0)
                    return parent.height - keyboardHeight
                return parent.height
            }
            var maxH = Math.min(parent.height * 0.75, Theme.scaled(500))
            if (keyboardActive && keyboardHeight > 0) {
                let available = parent.height - keyboardHeight - Theme.scaled(20)
                return Math.min(maxH, Math.max(Theme.scaled(200), available))
            }
            return maxH
        }
        x: root.isMobile ? 0 : (parent.width - width) / 2
        y: root.isMobile ? 0 : (parent.height - height) / 2

        background: Rectangle {
            color: Theme.surfaceColor
            radius: root.isMobile ? 0 : Theme.cardRadius
            border.width: root.isMobile ? 0 : 1
            border.color: Theme.primaryContrastColor
        }

        contentItem: ColumnLayout {
            spacing: 0

            // Header
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: Theme.scaled(44)

                // Cancel (mobile)
                AccessibleButton {
                    anchors.left: parent.left
                    anchors.leftMargin: Theme.scaled(8)
                    anchors.verticalCenter: parent.verticalCenter
                    text: TranslationManager.translate("common.cancel", "Cancel")
                    accessibleName: TranslationManager.translate("common.cancel", "Cancel")
                    visible: root.isMobile && !root.readOnly
                    onClicked: expandDialog.close()
                }

                Text {
                    anchors.horizontalCenter: root.isMobile ? parent.horizontalCenter : undefined
                    anchors.left: root.isMobile ? undefined : parent.left
                    anchors.leftMargin: root.isMobile ? 0 : Theme.scaled(16)
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.accessibleName
                    font: Theme.subtitleFont
                    color: Theme.textColor
                    Accessible.ignored: true
                }

                // Done/Close (mobile)
                AccessibleButton {
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.scaled(8)
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.readOnly
                        ? TranslationManager.translate("common.close", "Close")
                        : TranslationManager.translate("common.button.done", "Done")
                    accessibleName: root.readOnly
                        ? TranslationManager.translate("common.close", "Close")
                        : TranslationManager.translate("common.button.done", "Done")
                    primary: !root.readOnly
                    visible: root.isMobile
                    onClicked: {
                        Keyboard.commit()
                        if (!root.readOnly) {
                            root.text = dialogTextArea.text
                            root.editingFinished()
                        }
                        expandDialog.close()
                    }
                }

                HideKeyboardButton {
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.scaled(8)
                    anchors.verticalCenter: parent.verticalCenter
                    visible: !root.isMobile
                }

                Rectangle {
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: 1
                    color: Theme.borderColor
                }
            }

            ScrollView {
                id: dialogScrollView
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.margins: Theme.scaled(12)
                contentWidth: availableWidth
                ScrollBar.vertical.policy: ScrollBar.AsNeeded

                TextArea {
                    id: dialogTextArea
                    font: root.dialogFont
                    color: Theme.textColor
                    wrapMode: TextArea.Wrap
                    readOnly: root.readOnly
                    leftPadding: Theme.scaled(8)
                    rightPadding: Theme.scaled(8)
                    topPadding: Theme.scaled(8)
                    bottomPadding: Theme.scaled(8)
                    background: Rectangle {
                        color: Theme.backgroundColor
                        radius: Theme.scaled(4)
                    }

                    Accessible.role: Accessible.EditableText
                    Accessible.name: root.accessibleName
                    Accessible.description: text
                    Accessible.focusable: true

                    // Keep the cursor visible
                    onCursorRectangleChanged: {
                        if (!activeFocus) return
                        var flickable = dialogScrollView.contentItem as Flickable
                        if (!flickable) return
                        var cursorY = cursorRectangle.y
                        var cursorBottom = cursorY + cursorRectangle.height
                        var margin = Theme.scaled(20)
                        var maxContentY = Math.max(0, flickable.contentHeight - flickable.height)
                        if (cursorY < flickable.contentY + margin) {
                            flickable.contentY = Math.max(0, cursorY - margin)
                        } else if (cursorBottom + margin > flickable.contentY + flickable.height) {
                            flickable.contentY = Math.min(cursorBottom + margin - flickable.height, maxContentY)
                        }
                    }
                }
            }

            // Footer separator and buttons (desktop)
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: Theme.borderColor
                visible: !root.isMobile
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: Theme.scaled(52)
                Layout.leftMargin: Theme.scaled(12)
                Layout.rightMargin: Theme.scaled(12)
                spacing: Theme.scaled(8)
                visible: !root.isMobile

                Item { Layout.fillWidth: true }

                AccessibleButton {
                    text: TranslationManager.translate("common.cancel", "Cancel")
                    accessibleName: TranslationManager.translate("common.cancel", "Cancel")
                    visible: !root.readOnly
                    onClicked: expandDialog.close()
                }

                AccessibleButton {
                    text: root.readOnly ? TranslationManager.translate("common.close", "Close") : TranslationManager.translate("common.save", "Save")
                    accessibleName: root.readOnly ? TranslationManager.translate("common.close", "Close") : TranslationManager.translate("common.save", "Save")
                    primary: !root.readOnly
                    onClicked: {
                        Keyboard.commit()
                        if (!root.readOnly) {
                            root.text = dialogTextArea.text
                            root.editingFinished()
                        }
                        expandDialog.close()
                    }
                }
            }
        }
    }
}
