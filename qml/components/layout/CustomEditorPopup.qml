// Bound so nested delegates and the colour-picker Loader's sourceComponent resolve this
// file's ids. Every delegate with an injected model role declares it required, or Bound
// breaks it silently at runtime.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

DecenzaDialog {
    id: popup

    property string itemId: ""
    property string zoneName: ""
    property string pageContext: "idle"

    // Current values (set before opening)
    property string textContent: "Text"
    property string textAlign: "center"
    property string textAction: ""
    property string textLongPressAction: ""
    property string textDoubleclickAction: ""
    property string textEmoji: ""
    property string textImage: ""  // data: URL from LayoutService.prepareImage
    property string textBackgroundColor: ""
    property bool textHideBackground: false
    property bool showEmojiPicker: false
    property string imageRequestId: ""
    readonly property bool imageBusy: imageUpload.busy || imageRequestId !== ""
    property double editorRevision: -1
    property bool conflictNeedsReload: false
    property string _openedDraft: ""

    browserUnloadDirty: visible
        && (layoutWrite.busy || conflictNeedsReload || draftSnapshot() !== _openedDraft)

    modal: true
    closePolicy: layoutWrite.busy ? Dialog.NoAutoClose : Dialog.CloseOnEscape
    padding: Theme.spacingSmall

    // Wide popup at top of window to avoid keyboard
    parent: Overlay.overlay
    x: Math.round((parent.width - width) / 2)
    y: Theme.spacingSmall
    width: parent.width - Theme.spacingSmall * 2
    height: Math.min(mainColumn.implicitHeight + Theme.scaled(28) + Theme.scaled(4) + padding * 2, parent.height * 0.85)

    background: Rectangle {
        color: Theme.surfaceColor
        radius: Theme.cardRadius
        border.color: Theme.borderColor
        border.width: 1
    }

    onClosed: {
        if (imageUpload.busy) imageUpload.abort("cancelled")
        imageRequestId = ""
        showEmojiPicker = false
        actionPickerPopup.close()
        profilePickerPopup.close()
    }

    // Detect malformed HTML (tags inside attribute values) and strip to plain text
    function sanitizeHtml(html) {
        if (!html || html.indexOf("<") < 0) return html
        var inTag = false
        var inQuote = false
        for (let i = 0; i < html.length; i++) {
            let ch = html[i]
            if (inQuote) {
                if (ch === '"') inQuote = false
                else if (ch === '<') {
                    WebDebugLogger.warn("App", "CustomEditorPopup", ["Malformed HTML detected, stripping tags"].map(String).join(" "))
                    return html.replace(/<[^>]*>/g, "")
                }
            } else if (inTag) {
                if (ch === '"') inQuote = true
                else if (ch === '>') inTag = false
            } else {
                if (ch === '<') inTag = true
            }
        }
        return html
    }

    function openForItem(id, zone, props) {
        itemId = id
        zoneName = zone
        editorRevision = LayoutService.revision
        conflictNeedsReload = false
        textAlign = props.align || "center"
        textAction = props.action || ""
        textLongPressAction = props.longPressAction || ""
        textDoubleclickAction = props.doubleclickAction || ""
        textEmoji = props.emoji || ""
        textImage = props.image || ""
        textBackgroundColor = props.backgroundColor || ""
        textHideBackground = props.hideBackground || false
        showEmojiPicker = false

        var segments = props.segments
        WebDebugLogger.debug("App", "CustomEditorPopup", ["openForItem id:", id, "has segments:", segments ? segments.length : 0, "content:", (props.content || "").substring(0, 80)].map(String).join(" "))
        if (segments && segments.length > 0) {
            // Break the text binding before loading segments into the document
            contentInput.text = ""
            formatter.fromSegments(segments)
            WebDebugLogger.debug("App", "CustomEditorPopup", ["Loaded from segments"].map(String).join(" "))
        } else {
            // Legacy item — load HTML into TextArea directly
            let rawContent = props.content || (textImage !== "" ? "" : "Text")
            textContent = sanitizeHtml(rawContent)
            if (textContent !== rawContent) {
                WebDebugLogger.warn("App", "CustomEditorPopup", ["Sanitized legacy content for item (unsaved until Save):", id].map(String).join(" "))
            }
            contentInput.text = textContent
            WebDebugLogger.debug("App", "CustomEditorPopup", ["Loaded from HTML content:", textContent.substring(0, 80)].map(String).join(" "))
        }
        _openedDraft = draftSnapshot()
        open()
    }

    function draftSnapshot() {
        // Formatter reads do not themselves establish a QML binding dependency;
        // this explicit read makes editor keystrokes refresh the unload guard.
        const _ = contentInput.text
        return JSON.stringify({
            segments: formatter.toSegments(),
            align: textAlign,
            action: textAction,
            longPressAction: textLongPressAction,
            doubleclickAction: textDoubleclickAction,
            emoji: textEmoji,
            image: textImage,
            backgroundColor: textBackgroundColor,
            hideBackground: textHideBackground
        })
    }

    function reloadCurrentItem() {
        if (!conflictNeedsReload || layoutWrite.busy) return
        if (!LayoutService.itemIsConfigured(itemId)) {
            popup.close()
            return
        }
        openForItem(itemId, zoneName, LayoutService.getItemProperties(itemId))
    }

    function doSave() {
        if (layoutWrite.busy || conflictNeedsReload || imageBusy) return
        Keyboard.commit()
        var segments = formatter.toSegments()
        var html = formatter.segmentsToHtml(segments)
        WebDebugLogger.debug("App", "CustomEditorPopup", ["doSave segments:", JSON.stringify(segments)].map(String).join(" "))
        WebDebugLogger.debug("App", "CustomEditorPopup", ["doSave html:", html].map(String).join(" "))
        textContent = html || (textImage !== "" ? "" : "Text")

        var properties = {
            content: textContent,
            segments: segments,
            align: textAlign,
            action: textAction,
            longPressAction: textLongPressAction,
            doubleclickAction: textDoubleclickAction,
            emoji: textEmoji,
            image: textImage,
            backgroundColor: textBackgroundColor,
            hideBackground: textHideBackground
        }
        layoutWrite.submit("setItemProperties", { itemId: itemId, properties: properties }, editorRevision)
    }

    LayoutWrite {
        id: layoutWrite
        onFailed: message => layoutToast.show(message)
        onFinished: function(requestId, operation, success, reason) {
            if (operation !== "setItemProperties") return
            if (success) {
                popup.saved()
                popup.close()
            } else if (reason === "conflict") {
                popup.conflictNeedsReload = true
            }
        }
    }
    StatusToast { id: layoutToast; error: true }

    function finishImage(dataUrl: string, reason: string): void {
        imageRequestId = ""
        if (dataUrl === "") {
            if (reason === "cancelled") return
            layoutToast.show(reason === "invalidImage"
                ? TranslationManager.translate("customeditor.image.invalid", "That file isn't an image the app can read")
                : TranslationManager.translate("customeditor.image.failed", "Couldn't add the image (%1)").arg(reason))
            return
        }
        textImage = dataUrl
        textEmoji = ""
        // A new widget's placeholder would otherwise be saved beside the logo.
        if (contentInput.getText(0, contentInput.length) === "Text") contentInput.text = ""
    }

    DecenzaFileDialog {
        id: imagePicker
        title: TranslationManager.translate("customeditor.image.pick", "Choose an image")
        nameFilters: ["Images (*.png *.jpg *.jpeg *.webp *.svg)"]
        onAccepted: {
            if (popup.opened && !imageUpload.start([selectedFile], "widgetImage", ({})))
                popup.finishImage("", "uploadUnavailable")
        }
    }
    LocalFileTransfer {
        id: imageUpload
        onFinished: function(success, result, reason) {
            if (success) popup.imageRequestId = LayoutService.prepareImage(result.transferId)
            else popup.finishImage("", reason)
        }
    }
    Connections {
        target: LayoutService
        function onImagePrepared(requestId: string, dataUrl: string, reason: string): void {
            if (requestId === popup.imageRequestId) popup.finishImage(dataUrl, reason)
        }
    }

    component IconRowButton: Rectangle {
        id: rowButton
        property string text: ""
        property string accessibleName: text
        property color accent: Theme.primaryColor
        property color accentText: Theme.primaryTextColor
        signal clicked()

        Layout.preferredWidth: rowButtonText.implicitWidth + Theme.scaled(16)
        Layout.preferredHeight: Theme.scaled(28)
        radius: Theme.scaled(6)
        color: rowButtonMa.pressed ? accent : Theme.backgroundColor
        opacity: enabled ? 1.0 : 0.5
        border.color: accent
        border.width: 1
        Accessible.role: Accessible.Button
        Accessible.name: accessibleName
        Accessible.focusable: true
        Accessible.onPressAction: if (enabled) clicked()

        Text {
            id: rowButtonText
            anchors.centerIn: parent
            text: rowButton.text
            color: rowButtonMa.pressed ? Theme.textOnFill(rowButton.accent) : rowButton.accentText
            font: Theme.captionFont
            Accessible.ignored: true
        }
        MouseArea {
            id: rowButtonMa
            anchors.fill: parent
            onClicked: rowButton.clicked()
        }
    }

    function insertVariable(token) {
        var pos = contentInput.cursorPosition
        contentInput.insert(pos, token)
        contentInput.forceActiveFocus()
    }

    function substitutePreview(text) {
        if (!text) return ""
        var result = text
        result = result.replace(/%TEMP%/g, "92.3")
        result = result.replace(/%STEAM_TEMP%/g, "155\u00B0")
        result = result.replace(/%PRESSURE%/g, "9.0")
        result = result.replace(/%FLOW%/g, "2.1")
        result = result.replace(/%WATER%/g, "78")
        result = result.replace(/%WATER_ML%/g, "850")
        result = result.replace(/%STATE%/g, "Idle")
        result = result.replace(/%WEIGHT%/g, "36.2")
        result = result.replace(/%SHOT_TIME%/g, "28.5")
        result = result.replace(/%VOLUME%/g, "42")
        result = result.replace(/%TARGET_WEIGHT%/g, "36.0")
        result = result.replace(/%PROFILE%/g, "Adaptive v3")
        result = result.replace(/%TARGET_TEMP%/g, "93.0")
        result = result.replace(/%RATIO%/g, "2.0")
        result = result.replace(/%DOSE%/g, "18.0")
        result = result.replace(/%SCALE%/g, "Lunar")
        result = result.replace(/%GRIND%/g, "1.8.0")
        result = result.replace(/%RPM%/g, "1000")
        result = result.replace(/%GRINDER%/g, "Niche Zero")
        result = result.replace(/%MACHINE_READY%/g, "Ready")
        result = result.replace(/%MACHINE_READY_COLOR%/g, Theme.successColor)
        result = result.replace(/%CONNECTED%/g, "Online")
        result = result.replace(/%CONNECTED_COLOR%/g, Theme.successColor)
        result = result.replace(/%DEVICES%/g, "Machine + Scale")
        var now = new Date()
        result = result.replace(/%TIME%/g, Theme.clockTime(now))
        result = result.replace(/%DATE%/g, Qt.formatDate(now, "yyyy-MM-dd"))
        // Convert any emoji Unicode to <img> tags to avoid CoreText crash on macOS
        return Theme.replaceEmojiWithImg(result, Theme.bodyFont.pixelSize, true)  // user-authored template may contain markup
    }

    // Built once per popup, not per lookup: getActionLabel() is read from three bindings.
    // The table is a compile-time constant, so there is nothing to invalidate.
    readonly property var _actionLabels: LayoutService.layoutActionLabels()

    function getActionLabel(actionId) {
        if (!actionId) return TranslationManager.translate("customeditor.action.none", "None")
        // The label table, not the picker list: a stored action may be a legacy alias or
        // filtered out by this page's context, and would otherwise show as a raw id.
        var entry = popup._actionLabels[actionId]
        if (entry !== undefined)
            return TranslationManager.translate(entry.key, entry.fallback)
        // A parameterized action (command:loadProfile:<filename>) misses above;
        // resolve its stem through the same table.
        var stem = actionId.split(":").slice(0, 2).join(":")
        var stemEntry = popup._actionLabels[stem]
        if (stemEntry !== undefined) {
            let arg = actionId.substring(stem.length + 1)
            let label = TranslationManager.translate(stemEntry.key, stemEntry.fallback)
            if (stem === "command:loadProfile") {
                let profiles = ProfileService.availableProfiles
                for (let j = 0; j < profiles.length; j++) {
                    if (profiles[j].name === arg)
                        return label + ": " + profiles[j].title
                }
            }
            return label + ": " + arg
        }
        return actionId
    }

    contentItem: Item {
        enabled: !layoutWrite.busy
        HideKeyboardButton {
            anchors.right: parent.right
            anchors.rightMargin: Theme.scaled(8)
            anchors.top: parent.top
            anchors.topMargin: Theme.scaled(4)
            z: 10
        }

        Flickable {
            id: editorFlickable
            anchors.fill: parent
            anchors.bottomMargin: buttonRow.height + Theme.scaled(4)
            contentWidth: width
            contentHeight: mainColumn.implicitHeight
            clip: true
            flickableDirection: Flickable.VerticalFlick
            boundsBehavior: Flickable.StopAtBounds

            // Dismiss keyboard when tapping outside the text input area
            TapHandler {
                onTapped: function(eventPoint) {
                    if (contentInput.activeFocus) {
                        let pos = eventPoint.position
                        let mapped = editorFlickable.mapToItem(inputFlickable, pos.x, pos.y)
                        if (mapped.x >= 0 && mapped.y >= 0 &&
                            mapped.x <= inputFlickable.width && mapped.y <= inputFlickable.height) {
                            return
                        }
                        contentInput.focus = false
                        Keyboard.hide()
                    }
                }
            }

            ScrollBar.vertical: ScrollBar {
                policy: editorFlickable.contentHeight > editorFlickable.height
                        ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            }

            ColumnLayout {
                id: mainColumn
                width: editorFlickable.width - editorFlickable.ScrollBar.vertical.width
                spacing: Theme.scaled(4)

                Text {
                    visible: popup.conflictNeedsReload
                    Layout.fillWidth: true
                    text: TranslationManager.translate("layoutEditor.reloadDiscardsDraft",
                        "The layout changed elsewhere. Reloading will discard this draft.")
                    color: Theme.errorColor
                    font: Theme.captionFont
                    wrapMode: Text.Wrap
                    Accessible.role: Accessible.AlertMessage
                }

            // === ROW 1: Icon/Emoji selector ===
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(8)

                Text {
                    text: TranslationManager.translate("customeditor.label.icon", "Icon")
                    color: Theme.textSecondaryColor
                    font: Theme.captionFont
                    Layout.alignment: Qt.AlignVCenter
                }

                // Current icon preview
                Rectangle {
                    Layout.preferredWidth: Theme.scaled(40)
                    Layout.preferredHeight: Theme.scaled(40)
                    radius: Theme.scaled(6)
                    color: Theme.backgroundColor
                    border.color: Theme.borderColor
                    border.width: 1

                    // Emoji/icon preview
                    ThemedIcon {
                        visible: popup.textEmoji !== ""
                        anchors.centerIn: parent
                        source: visible ? Theme.emojiToImage(popup.textEmoji) : ""
                        iconSize: Theme.scaled(28)
                    }

                    WidgetImage {
                        visible: popup.textImage !== ""
                        anchors.centerIn: parent
                        source: popup.textImage
                        imageHeight: Theme.scaled(32)
                        width: Math.min(implicitWidth, Theme.scaled(32))
                    }

                    // Empty state
                    Text {
                        visible: popup.textEmoji === "" && popup.textImage === ""
                        anchors.centerIn: parent
                        text: "—"
                        color: Theme.textSecondaryColor
                        font: Theme.captionFont
                    }
                }

                IconRowButton {
                    text: popup.showEmojiPicker ? TranslationManager.translate("customeditor.button.hidePicker", "Hide Picker")
                                                : TranslationManager.translate("customeditor.button.pickIcon", "Pick Icon")
                    onClicked: popup.showEmojiPicker = !popup.showEmojiPicker
                }

                IconRowButton {
                    enabled: !popup.imageBusy && ImportService.ready && LayoutService.ready
                    text: popup.imageBusy ? TranslationManager.translate("customeditor.button.addingImage", "Adding image…")
                                          : TranslationManager.translate("customeditor.button.chooseImage", "Choose image")
                    onClicked: imagePicker.open()
                }

                IconRowButton {
                    visible: popup.textEmoji !== "" || popup.textImage !== ""
                    enabled: !popup.imageBusy
                    text: TranslationManager.translate("common.button.clear", "Clear")
                    accessibleName: TranslationManager.translate("customeditor.button.clearIcon", "Clear icon")
                    accent: Theme.errorColor
                    accentText: Theme.errorColor
                    onClicked: {
                        popup.textEmoji = ""
                        popup.textImage = ""
                    }
                }

                Item { Layout.fillWidth: true }
            }

            // Emoji picker (expandable)
            EmojiPicker {
                visible: popup.showEmojiPicker
                enabled: !popup.imageBusy
                Layout.fillWidth: true
                selectedValue: popup.textEmoji
                onSelected: function(value) {
                    popup.textEmoji = value
                    popup.textImage = ""
                }
                onCleared: popup.textEmoji = ""
            }

            // === ROW 2: Content input + Preview ===
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(6)

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Theme.scaled(112)
                    color: Theme.backgroundColor
                    radius: Theme.scaled(6)
                    border.color: contentInput.activeFocus ? Theme.primaryColor : Theme.borderColor
                    border.width: 1

                    Flickable {
                        id: inputFlickable
                        anchors.fill: parent
                        anchors.margins: Theme.scaled(4)
                        clip: true
                        flickableDirection: Flickable.VerticalFlick
                        boundsBehavior: Flickable.StopAtBounds

                        TextArea.flickable: TextArea {
                            id: contentInput
                            text: popup.textContent
                            textFormat: TextEdit.RichText
                            color: Theme.textColor
                            font: Theme.bodyFont
                            placeholderText: TranslationManager.translate("customeditor.placeholder.enterText", "Enter text")
                            placeholderTextColor: Theme.textSecondaryColor
                            wrapMode: Text.Wrap
                            background: null
                            Accessible.role: Accessible.EditableText
                            Accessible.name: TranslationManager.translate("customeditor.placeholder.enterText", "Enter text")
                            Accessible.description: text
                            Accessible.focusable: true
                            topPadding: 0
                            bottomPadding: 0
                            leftPadding: 0
                            rightPadding: 0

                            // Selection is saved by DocumentFormatter.savedSelectionStart/End
                            onActiveFocusChanged: if (!activeFocus) Keyboard.hide()

                            DocumentFormatter {
                                id: formatter
                                document: contentInput.textDocument
                                selectionStart: contentInput.selectionStart
                                selectionEnd: contentInput.selectionEnd
                                cursorPosition: contentInput.cursorPosition
                            }
                        }

                        ScrollBar.vertical: ScrollBar {
                            width: Theme.scaled(4)
                            policy: inputFlickable.contentHeight > inputFlickable.height
                                    ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                        }
                    }
                }

                // Preview column: Full + Bar previews (1:1 match with CustomItem rendering)
                Column {
                    id: previewCol
                    spacing: Theme.scaled(4)

                    readonly property string previewHtml: {
                        var _ = contentInput.text  // Trigger re-evaluation on content changes
                        var segments = formatter.toSegments()
                        var html = formatter.segmentsToHtml(segments)
                        return popup.substitutePreview(html || (hasImage ? "" : "Text"))
                    }
                    readonly property bool hasAction: popup.textAction !== "" || popup.textLongPressAction !== "" || popup.textDoubleclickAction !== ""
                    readonly property bool hasEmoji: popup.textEmoji !== ""
                    readonly property bool hasImage: popup.textImage !== ""
                    readonly property bool stacked: hasEmoji || hasImage
                    // Mirrors CustomItem's fill and text colours, without its live states (the
                    // brew override highlight, the zone's candidate fill).
                    readonly property color tileBase: popup.textBackgroundColor || (hasAction ? Theme.actionTileColor : Theme.surfaceColor)
                    readonly property color tileFill: Theme.tileFill(tileBase)
                    readonly property color fullTextColor: fpBackground.visible
                        ? Theme.contentColorOn(tileFill, Theme.primaryContrastColor) : Theme.textColor

                    // --- Full mode preview (CustomItem full mode) ---
                    Text {
                        text: TranslationManager.translate("customeditor.preview.full", "Full")
                        color: Theme.textSecondaryColor
                        font.family: Theme.captionFont.family
                        font.pixelSize: Theme.scaled(9)
                    }

                    Item {
                        width: previewCol.stacked
                            ? Math.max(Theme.scaled(150), Math.max(fpEmojiText.implicitWidth, fpImage.implicitWidth) + Theme.scaled(24))
                            : (fpText.implicitWidth + Theme.scaled(16) + (previewCol.hasAction ? Theme.scaled(16) : 0))
                        height: previewCol.stacked
                            ? Theme.scaled(120)
                            : (fpText.implicitHeight + Theme.scaled(16) + (previewCol.hasAction ? Theme.scaled(8) : 0))

                        Rectangle {
                            id: fpBackground
                            visible: !popup.textHideBackground && (previewCol.hasAction || previewCol.stacked)
                            anchors.fill: parent
                            color: previewCol.tileFill
                            radius: Theme.cardRadius
                        }

                        // Icon or image above text
                        Column {
                            visible: previewCol.stacked
                            anchors.centerIn: parent
                            spacing: Theme.spacingSmall

                            WidgetImage {
                                id: fpImage
                                visible: previewCol.hasImage
                                source: popup.textImage
                                imageHeight: previewCol.previewHtml !== "" ? Theme.scaled(64) : Theme.scaled(96)
                                anchors.horizontalCenter: parent.horizontalCenter
                            }

                            ThemedIcon {
                                visible: previewCol.hasEmoji
                                source: previewCol.hasEmoji ? Theme.emojiToImage(popup.textEmoji) : ""
                                iconSize: Theme.scaled(48)
                                color: previewCol.fullTextColor
                                anchors.horizontalCenter: parent.horizontalCenter
                            }

                            Text {
                                id: fpEmojiText
                                visible: text !== ""
                                text: previewCol.previewHtml
                                // RichText, matching CustomItem: the saved format is CSS spans,
                                // which StyledText drops (qquickstyledtext.cpp:450-451).
                                textFormat: Text.RichText
                                color: previewCol.fullTextColor
                                font: Theme.bodyFont
                                horizontalAlignment: Text.AlignHCenter
                                anchors.horizontalCenter: parent.horizontalCenter
                            }
                        }

                        // Text only
                        Text {
                            id: fpText
                            visible: !previewCol.stacked
                            anchors.centerIn: parent
                            width: parent.width > 0 ? parent.width - (previewCol.hasAction ? Theme.scaled(24) : 0) : implicitWidth
                            text: previewCol.previewHtml
                            textFormat: Text.RichText
                            color: previewCol.fullTextColor
                            font: Theme.bodyFont
                            horizontalAlignment: popup.textAlign === "left" ? Text.AlignLeft
                                : popup.textAlign === "right" ? Text.AlignRight : Text.AlignHCenter
                            wrapMode: Text.Wrap
                        }
                    }

                    // --- Bar mode preview (CustomItem compact mode) ---
                    Text {
                        text: TranslationManager.translate("customeditor.preview.bar", "Bar")
                        color: Theme.textSecondaryColor
                        font.family: Theme.captionFont.family
                        font.pixelSize: Theme.scaled(9)
                    }

                    Item {
                        width: bpRow.implicitWidth + (previewCol.hasAction || popup.textBackgroundColor !== "" ? Theme.scaled(16) : 0)
                        height: Theme.bottomBarHeight

                        Rectangle {
                            id: bpBackground
                            visible: !popup.textHideBackground && (previewCol.hasAction || popup.textBackgroundColor !== "")
                            anchors.fill: parent
                            anchors.topMargin: Theme.spacingSmall
                            anchors.bottomMargin: Theme.spacingSmall
                            color: previewCol.tileFill
                            radius: Theme.cardRadius
                        }

                        RowLayout {
                            id: bpRow
                            anchors.centerIn: parent
                            spacing: Theme.spacingSmall

                            ThemedIcon {
                                visible: previewCol.hasEmoji
                                source: visible ? Theme.emojiToImage(popup.textEmoji) : ""
                                iconSize: Theme.scaled(28)
                                color: bpText.color
                                Layout.alignment: Qt.AlignVCenter
                            }

                            WidgetImage {
                                visible: previewCol.hasImage
                                source: popup.textImage
                                imageHeight: Theme.bottomBarHeight - 2 * Theme.spacingSmall
                                Layout.alignment: Qt.AlignVCenter
                            }

                            Text {
                                id: bpText
                                visible: text !== ""
                                text: previewCol.previewHtml
                                // RichText + clip, matching CustomItem's compact rendering:
                                // Qt ignores elide and maximumLineCount on RichText.
                                textFormat: Text.RichText
                                clip: true
                                color: bpBackground.visible ? Theme.contentColorOn(previewCol.tileFill, Theme.textColor)
                                                            : Theme.textColor
                                font: Theme.bodyFont
                            }
                        }
                    }
                }
            }

            // === ROW 3: Three columns — Format/Color | Variables | Actions ===
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(6)

                // --- LEFT COLUMN: Format + Color ---
                ColumnLayout {
                    Layout.alignment: Qt.AlignTop
                    Layout.fillWidth: true
                    spacing: Theme.scaled(4)

                    // Format toolbar
                    Text {
                        text: TranslationManager.translate("customeditor.label.format", "Format")
                        color: Theme.textSecondaryColor
                        font: Theme.captionFont
                    }

                    RowLayout {
                        spacing: Theme.scaled(4)

                        // Bold
                        Rectangle {
                            Layout.preferredWidth: Theme.scaled(30); Layout.preferredHeight: Theme.scaled(30)
                            radius: Theme.scaled(4)
                            color: formatter.bold ? Theme.primaryColor : (boldMa.pressed ? Qt.darker(Theme.backgroundColor, 1.3) : Theme.backgroundColor)
                            border.color: Theme.borderColor; border.width: 1
                            Accessible.role: Accessible.Button
                            Accessible.name: TranslationManager.translate("customeditor.format.bold", "Bold") + (formatter.bold ? ", " + TranslationManager.translate("common.state.on", "on") : ", " + TranslationManager.translate("common.state.off", "off"))
                            Accessible.focusable: true
                            Accessible.onPressAction: boldMa.clicked(null)
                            Text {
                                anchors.centerIn: parent; text: "B"
                                color: formatter.bold ? Theme.primaryContentColor : Theme.textColor; font.bold: true
                                font.pixelSize: Theme.captionFont.pixelSize
                                Accessible.ignored: true
                            }
                            MouseArea { id: boldMa; anchors.fill: parent; onClicked: formatter.toggleBold() }
                        }

                        // Italic
                        Rectangle {
                            Layout.preferredWidth: Theme.scaled(30); Layout.preferredHeight: Theme.scaled(30)
                            radius: Theme.scaled(4)
                            color: formatter.italic ? Theme.primaryColor : (italicMa.pressed ? Qt.darker(Theme.backgroundColor, 1.3) : Theme.backgroundColor)
                            border.color: Theme.borderColor; border.width: 1
                            Accessible.role: Accessible.Button
                            Accessible.name: TranslationManager.translate("customeditor.format.italic", "Italic") + (formatter.italic ? ", " + TranslationManager.translate("common.state.on", "on") : ", " + TranslationManager.translate("common.state.off", "off"))
                            Accessible.focusable: true
                            Accessible.onPressAction: italicMa.clicked(null)
                            Text {
                                anchors.centerIn: parent; text: "I"
                                color: formatter.italic ? Theme.primaryContentColor : Theme.textColor; font.italic: true
                                font.pixelSize: Theme.captionFont.pixelSize
                                Accessible.ignored: true
                            }
                            MouseArea { id: italicMa; anchors.fill: parent; onClicked: formatter.toggleItalic() }
                        }

                        Rectangle { Layout.preferredWidth: 1; Layout.preferredHeight: Theme.scaled(20); color: Theme.borderColor }

                        // Font sizes
                        Repeater {
                            model: [
                                { label: "S", size: 12 },
                                { label: "M", size: 18 },
                                { label: "L", size: 28 },
                                { label: "XL", size: 48 }
                            ]
                            Rectangle {
                                id: sizeSwatch
                                required property var modelData
                                readonly property bool isActive: formatter.currentFontSize === sizeSwatch.modelData.size
                                width: Theme.scaled(30); height: Theme.scaled(30)
                                radius: Theme.scaled(4)
                                color: sizeSwatch.isActive ? Theme.primaryColor : (sizeMa.pressed ? Qt.darker(Theme.backgroundColor, 1.3) : Theme.backgroundColor)
                                border.color: Theme.borderColor; border.width: 1
                                Accessible.role: Accessible.Button
                                Accessible.name: TranslationManager.translate("customeditor.format.fontSize", "Font size") + " " + sizeSwatch.modelData.label + (sizeSwatch.isActive ? ", " + TranslationManager.translate("combobox.selected", "Selected") : "")
                                Accessible.focusable: true
                                Accessible.onPressAction: sizeMa.clicked(null)
                                Text {
                                    anchors.centerIn: parent; text: sizeSwatch.modelData.label
                                    color: sizeSwatch.isActive ? Theme.primaryContentColor : Theme.textColor; font: Theme.captionFont
                                    Accessible.ignored: true
                                }
                                MouseArea { id: sizeMa; anchors.fill: parent; onClicked: formatter.setFontSize(sizeSwatch.modelData.size) }
                            }
                        }
                    }

                    // Alignment
                    RowLayout {
                        spacing: Theme.scaled(4)

                        Repeater {
                            model: [
                                { icon: "qrc:/icons/AlignLeft.svg", align: "left" },
                                { icon: "qrc:/icons/AlignCenter.svg", align: "center" },
                                { icon: "qrc:/icons/AlignRight.svg", align: "right" }
                            ]
                            Rectangle {
                                id: alignSwatch
                                required property var modelData
                                width: Theme.scaled(30); height: Theme.scaled(30)
                                radius: Theme.scaled(4)
                                color: popup.textAlign === alignSwatch.modelData.align ? Theme.primaryColor : Theme.backgroundColor
                                border.color: Theme.borderColor; border.width: 1
                                Accessible.role: Accessible.Button
                                Accessible.name: TranslationManager.translate("customeditor.format.align", "Align") + " " + alignSwatch.modelData.align + (popup.textAlign === alignSwatch.modelData.align ? ", " + TranslationManager.translate("combobox.selected", "Selected") : "")
                                Accessible.focusable: true
                                Accessible.onPressAction: alignMa.clicked(null)
                                ColoredIcon {
                                    anchors.centerIn: parent
                                    source: alignSwatch.modelData.icon
                                    iconWidth: Theme.scaled(16)
                                    iconHeight: Theme.scaled(16)
                                    iconColor: popup.textAlign === alignSwatch.modelData.align ? Theme.primaryContentColor : Theme.textColor
                                }
                                MouseArea { id: alignMa; anchors.fill: parent; onClicked: popup.textAlign = alignSwatch.modelData.align }
                            }
                        }
                    }

                    // Color swatches
                    RowLayout {
                        spacing: Theme.scaled(6)

                        Text {
                            text: TranslationManager.translate("customeditor.label.color", "Color")
                            color: Theme.textSecondaryColor
                            font: Theme.captionFont
                        }

                        Rectangle {
                            Layout.preferredWidth: Theme.scaled(26); Layout.preferredHeight: Theme.scaled(26)
                            radius: Theme.scaled(13)
                            color: formatter.currentColor || "#ffffff"
                            border.color: Theme.borderColor; border.width: 1
                            Accessible.role: Accessible.Button
                            Accessible.name: TranslationManager.translate("customeditor.label.textColor", "Text color")
                            Accessible.focusable: true
                            Accessible.onPressAction: textColorMa.clicked(null)
                            MouseArea {
                                id: textColorMa
                                anchors.fill: parent
                                onClicked: {
                                    Keyboard.commit()
                                    colorPickerPopup.mode = "text"
                                    colorPickerPopup.initialColor = Qt.color(formatter.currentColor || "#ffffff")
                                    colorPickerPopup.open()
                                }
                            }
                        }

                        // Clear text color
                        Rectangle {
                            Layout.preferredWidth: Theme.scaled(22); Layout.preferredHeight: Theme.scaled(22)
                            radius: Theme.scaled(11)
                            color: clearFgMa.pressed ? Theme.errorColor : "transparent"
                            border.color: Theme.errorColor; border.width: 1
                            Accessible.role: Accessible.Button
                            Accessible.name: TranslationManager.translate("customeditor.button.clearTextColor", "Clear text color")
                            Accessible.focusable: true
                            Accessible.onPressAction: clearFgMa.clicked(null)
                            Text {
                                anchors.centerIn: parent
                                text: "\u00D7"
                                color: clearFgMa.pressed ? Theme.textOnFill(Theme.errorColor) : Theme.errorColor
                                font.pixelSize: Theme.scaled(12)
                                Accessible.ignored: true
                            }
                            MouseArea {
                                id: clearFgMa
                                anchors.fill: parent
                                onClicked: formatter.clearFormatting()
                            }
                        }

                        Text {
                            text: TranslationManager.translate("customeditor.label.bg", "Bg")
                            color: Theme.textSecondaryColor
                            font: Theme.captionFont
                        }

                        Rectangle {
                            Layout.preferredWidth: Theme.scaled(26); Layout.preferredHeight: Theme.scaled(26)
                            radius: Theme.scaled(13)
                            color: popup.textBackgroundColor || Theme.backgroundColor
                            border.color: popup.textBackgroundColor ? Theme.primaryContrastColor : Theme.borderColor
                            border.width: popup.textBackgroundColor ? 2 : 1
                            Accessible.role: Accessible.Button
                            Accessible.name: TranslationManager.translate("customeditor.label.backgroundColor", "Background color")
                            Accessible.focusable: true
                            Accessible.onPressAction: bgColorMa.clicked(null)

                            Text {
                                visible: !popup.textBackgroundColor
                                anchors.centerIn: parent
                                text: "\u00D7"
                                color: Theme.textSecondaryColor
                                font.pixelSize: Theme.scaled(10)
                                Accessible.ignored: true
                            }

                            MouseArea {
                                id: bgColorMa
                                anchors.fill: parent
                                onClicked: {
                                    Keyboard.commit()
                                    colorPickerPopup.mode = "bg"
                                    colorPickerPopup.initialColor = popup.textBackgroundColor
                                        ? Qt.color(popup.textBackgroundColor) : Qt.color("#333333")
                                    colorPickerPopup.open()
                                }
                            }
                        }

                        // Clear bg
                        Rectangle {
                            visible: popup.textBackgroundColor !== ""
                            Layout.preferredWidth: Theme.scaled(22); Layout.preferredHeight: Theme.scaled(22)
                            radius: Theme.scaled(11)
                            color: clearBgMa.pressed ? Theme.errorColor : "transparent"
                            border.color: Theme.errorColor; border.width: 1
                            Accessible.role: Accessible.Button
                            Accessible.name: TranslationManager.translate("customeditor.button.clearBgColor", "Clear background color")
                            Accessible.focusable: true
                            Accessible.onPressAction: clearBgMa.clicked(null)
                            Text {
                                anchors.centerIn: parent
                                text: "\u00D7"
                                color: clearBgMa.pressed ? Theme.textOnFill(Theme.errorColor) : Theme.errorColor
                                font.pixelSize: Theme.scaled(12)
                                Accessible.ignored: true
                            }
                            MouseArea {
                                id: clearBgMa
                                anchors.fill: parent
                                onClicked: popup.textBackgroundColor = ""
                            }
                        }

                        // Hide background toggle
                        Rectangle {
                            Layout.preferredWidth: noBgText.implicitWidth + Theme.scaled(12)
                            Layout.preferredHeight: Theme.scaled(22)
                            radius: Theme.scaled(11)
                            color: popup.textHideBackground ? Theme.primaryColor : "transparent"
                            border.color: popup.textHideBackground ? Theme.primaryColor : Theme.borderColor
                            border.width: 1
                            Accessible.role: Accessible.Button
                            Accessible.name: TranslationManager.translate("customeditor.button.hideBackground", "Hide background") + (popup.textHideBackground ? ", " + TranslationManager.translate("common.state.on", "on") : ", " + TranslationManager.translate("common.state.off", "off"))
                            Accessible.focusable: true
                            Accessible.onPressAction: noBgMa.clicked(null)
                            Text {
                                id: noBgText
                                anchors.centerIn: parent
                                text: TranslationManager.translate("customeditor.button.noBg", "No Bg")
                                color: popup.textHideBackground ? Theme.primaryContentColor : Theme.textSecondaryColor
                                font: Theme.captionFont
                                Accessible.ignored: true
                            }
                            MouseArea {
                                id: noBgMa
                                anchors.fill: parent
                                onClicked: popup.textHideBackground = !popup.textHideBackground
                            }
                        }
                    }
                }

                // Vertical separator
                Rectangle {
                    Layout.fillHeight: true
                    Layout.preferredWidth: 1
                    color: Theme.borderColor
                }

                // --- CENTER COLUMN: Variables button ---
                ColumnLayout {
                    Layout.preferredWidth: Theme.scaled(85)
                    Layout.maximumWidth: Theme.scaled(100)
                    Layout.fillHeight: true
                    spacing: Theme.scaled(2)

                    Text {
                        text: TranslationManager.translate("customeditor.label.variables", "Variables")
                        color: Theme.textSecondaryColor
                        font: Theme.captionFont
                    }

                    AccessibleButton {
                        Layout.fillWidth: true
                        text: TranslationManager.translate("customeditor.insertVariable", "Insert...")
                        accessibleName: TranslationManager.translate("customeditor.insertVariable.accessible", "Insert variable")
                        onClicked: variablePickerDialog.open()
                    }
                }

                // Vertical separator
                Rectangle {
                    Layout.fillHeight: true
                    Layout.preferredWidth: 1
                    color: Theme.borderColor
                }

                // --- RIGHT COLUMN: Actions (3 gesture selectors) ---
                ColumnLayout {
                    Layout.preferredWidth: Theme.scaled(110)
                    Layout.maximumWidth: Theme.scaled(130)
                    Layout.alignment: Qt.AlignTop
                    spacing: Theme.scaled(4)

                    Text {
                        text: TranslationManager.translate("customeditor.label.actions", "Actions")
                        color: Theme.textSecondaryColor
                        font: Theme.captionFont
                    }

                    GestureActionRow {
                        gestureLabel: TranslationManager.translate("customeditor.gesture.click", "Click:")
                        accessibleLabel: TranslationManager.translate("customeditor.accessible.clickAction", "Click action")
                        actionId: popup.textAction
                        actionLabel: popup.getActionLabel(popup.textAction)
                        onPicked: { actionPickerPopup.gesture = "click"; actionPickerPopup.open() }
                    }

                    GestureActionRow {
                        gestureLabel: TranslationManager.translate("customeditor.gesture.long", "Long:")
                        accessibleLabel: TranslationManager.translate("customeditor.accessible.longPressAction", "Long press action")
                        actionId: popup.textLongPressAction
                        actionLabel: popup.getActionLabel(popup.textLongPressAction)
                        onPicked: { actionPickerPopup.gesture = "longpress"; actionPickerPopup.open() }
                    }

                    GestureActionRow {
                        gestureLabel: TranslationManager.translate("customeditor.gesture.dblclick", "DblClk:")
                        accessibleLabel: TranslationManager.translate("customeditor.accessible.dblClickAction", "Double click action")
                        actionId: popup.textDoubleclickAction
                        actionLabel: popup.getActionLabel(popup.textDoubleclickAction)
                        onPicked: { actionPickerPopup.gesture = "doubleclick"; actionPickerPopup.open() }
                    }
                }
            }

            }
        }

        // === Buttons (outside ScrollView, always visible and clickable) ===
        RowLayout {
            id: buttonRow
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            spacing: Theme.scaled(4)

            Item { Layout.fillWidth: true }

            // Cancel
            Rectangle {
                Layout.preferredWidth: Theme.scaled(70)
                Layout.preferredHeight: Theme.scaled(28)
                radius: Theme.scaled(6)
                color: cancelMa.pressed ? Qt.darker(Theme.backgroundColor, 1.2) : Theme.backgroundColor
                border.color: Theme.borderColor; border.width: 1
                Accessible.role: Accessible.Button
                Accessible.name: TranslationManager.translate("common.button.cancel", "Cancel")
                Accessible.focusable: true
                Accessible.onPressAction: cancelMa.clicked(null)

                Text {
                    anchors.centerIn: parent
                    text: TranslationManager.translate("common.button.cancel", "Cancel")
                    color: Theme.textColor
                    font: Theme.captionFont
                    Accessible.ignored: true
                }
                MouseArea { id: cancelMa; anchors.fill: parent; enabled: !layoutWrite.busy; onClicked: popup.close() }
            }

            AccessibleButton {
                visible: popup.conflictNeedsReload
                enabled: !layoutWrite.busy
                text: TranslationManager.translate("common.button.reload", "Reload")
                accessibleName: TranslationManager.translate("layoutEditor.reloadDiscard", "Reload current layout and discard draft")
                onClicked: popup.reloadCurrentItem()
            }

            // Save
            Rectangle {
                Layout.preferredWidth: Theme.scaled(70)
                Layout.preferredHeight: Theme.scaled(28)
                radius: Theme.scaled(6)
                enabled: !layoutWrite.busy && !popup.conflictNeedsReload && !popup.imageBusy
                color: saveMa.pressed ? Qt.darker(Theme.primaryColor, 1.2) : Theme.primaryColor
                opacity: popup.conflictNeedsReload || popup.imageBusy ? 0.5 : 1.0
                Accessible.role: Accessible.Button
                Accessible.name: TranslationManager.translate("common.button.save", "Save")
                Accessible.focusable: true
                Accessible.onPressAction: saveMa.clicked(null)

                Text {
                    anchors.centerIn: parent
                    text: TranslationManager.translate("common.button.save", "Save")
                    color: Theme.primaryContentColor
                    font: Theme.captionFont
                    Accessible.ignored: true
                }
                MouseArea { id: saveMa; anchors.fill: parent; onClicked: popup.doSave() }
            }
        }
    }

    // === Color picker popup (deferred via Loader) ===
    DecenzaDialog {
        id: colorPickerPopup
        property string mode: "text"  // "text" or "bg"
        property color initialColor: "#ffffff"

        parent: Overlay.overlay
        modal: true
        closePolicy: Dialog.CloseOnEscape | Dialog.CloseOnPressOutside
        padding: Theme.spacingMedium

        x: Theme.spacingSmall
        y: Theme.spacingSmall
        width: parent.width - Theme.spacingSmall * 2
        height: parent.height * 0.38

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.color: Theme.borderColor
            border.width: 1
        }

        onOpened: cpLoader.active = true
        onClosed: cpLoader.active = false

        contentItem: Loader {
            id: cpLoader
            active: false
            sourceComponent: ColumnLayout {
                spacing: Theme.scaled(6)

                // Seeded here, not from the Loader's onLoaded: `item` is only a QObject there.
                Component.onCompleted: cpEditorInner.setColor(colorPickerPopup.initialColor)

                RowLayout {
                    spacing: Theme.spacingMedium
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    ColorEditor {
                        id: cpEditorInner
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                    }

                    ColumnLayout {
                        Layout.alignment: Qt.AlignVCenter
                        spacing: Theme.scaled(8)

                        Rectangle {
                            Layout.preferredWidth: Theme.scaled(48); Layout.preferredHeight: Theme.scaled(48)
                            radius: Theme.scaled(8)
                            color: cpEditorInner.color
                            border.color: Theme.primaryContrastColor; border.width: 2
                            Layout.alignment: Qt.AlignHCenter
                        }

                        Text {
                            text: colorPickerPopup.mode === "text" ? TranslationManager.translate("customeditor.colorpicker.textColor", "Text Color") : TranslationManager.translate("customeditor.colorpicker.background", "Background")
                            color: Theme.textSecondaryColor
                            font: Theme.captionFont
                            Layout.alignment: Qt.AlignHCenter
                        }

                        Rectangle {
                            Layout.preferredWidth: Theme.scaled(80)
                            Layout.preferredHeight: Theme.scaled(32)
                            radius: Theme.scaled(6)
                            color: cpApplyMa.pressed ? Qt.darker(Theme.primaryColor, 1.2) : Theme.primaryColor
                            Accessible.role: Accessible.Button
                            Accessible.name: TranslationManager.translate("common.button.apply", "Apply")
                            Accessible.focusable: true
                            Accessible.onPressAction: cpApplyMa.clicked(null)
                            Text { anchors.centerIn: parent; text: TranslationManager.translate("common.button.apply", "Apply"); color: Theme.primaryContentColor; font: Theme.captionFont; Accessible.ignored: true }
                            MouseArea {
                                id: cpApplyMa
                                anchors.fill: parent
                                onClicked: {
                                    var c = cpEditorInner.color.toString()
                                    if (colorPickerPopup.mode === "text") {
                                        formatter.setColorOnRange(c, formatter.savedSelectionStart, formatter.savedSelectionEnd)
                                    } else {
                                        popup.textBackgroundColor = c
                                    }
                                    colorPickerPopup.close()
                                }
                            }
                        }

                        Rectangle {
                            Layout.preferredWidth: Theme.scaled(80)
                            Layout.preferredHeight: Theme.scaled(32)
                            radius: Theme.scaled(6)
                            color: cpCloseMa.pressed ? Qt.darker(Theme.backgroundColor, 1.2) : Theme.backgroundColor
                            border.color: Theme.borderColor; border.width: 1
                            Accessible.role: Accessible.Button
                            Accessible.name: TranslationManager.translate("common.button.close", "Close")
                            Accessible.focusable: true
                            Accessible.onPressAction: cpCloseMa.clicked(null)
                            Text { anchors.centerIn: parent; text: TranslationManager.translate("common.button.close", "Close"); color: Theme.textColor; font: Theme.captionFont; Accessible.ignored: true }
                            MouseArea { id: cpCloseMa; anchors.fill: parent; onClicked: colorPickerPopup.close() }
                        }
                    }
                }

                // Theme color swatches — quick pick
                Flow {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(4)

                    Repeater {
                        model: [
                            { color: "#ffffff", label: TranslationManager.translate("customEditor.colorWhite", "White") },
                            { color: "#000000", label: TranslationManager.translate("customEditor.colorBlack", "Black") },
                            { color: Theme.temperatureColor, label: TranslationManager.translate("customEditor.colorTemperature", "Temperature") },
                            { color: Theme.errorColor, label: TranslationManager.translate("customEditor.colorError", "Error") },
                            { color: Theme.warningColor, label: TranslationManager.translate("customEditor.colorWarning", "Warning") },
                            { color: Theme.accentColor, label: TranslationManager.translate("customEditor.colorAccent", "Accent") },
                            { color: Theme.successColor, label: TranslationManager.translate("customEditor.colorSuccess", "Success") },
                            { color: Theme.pressureColor, label: TranslationManager.translate("customEditor.colorPressure", "Pressure") },
                            { color: Theme.primaryColor, label: TranslationManager.translate("customEditor.colorPrimary", "Primary") },
                            { color: Theme.flowColor, label: TranslationManager.translate("customEditor.colorFlow", "Flow") },
                            { color: Theme.weightColor, label: TranslationManager.translate("customEditor.colorWeight", "Weight") },
                            { color: Theme.textSecondaryColor, label: TranslationManager.translate("customEditor.colorSecondary", "Secondary") }
                        ].concat(BelkaPortal.owned ? [
                            { color: Theme.portalEcColor, label: TranslationManager.translate("portal.legendEc", "PORTAL EC") },
                            { color: Theme.portalTemperatureColor, label: TranslationManager.translate("portal.legendTemp", "PORTAL temp") }
                        ] : [])
                        Rectangle {
                            id: colorSwatch
                            required property var modelData
                            width: Theme.scaled(22); height: Theme.scaled(22)
                            radius: width / 2
                            color: colorSwatch.modelData.color
                            border.color: swatchMa.containsMouse ? Theme.primaryContrastColor : Theme.borderColor
                            border.width: swatchMa.containsMouse ? 2 : 1
                            Accessible.role: Accessible.Button
                            Accessible.name: colorSwatch.modelData.label + " " + TranslationManager.translate("customeditor.accessible.colorSwatch", "color swatch")
                            Accessible.focusable: true
                            Accessible.onPressAction: swatchMa.clicked(null)

                            MouseArea {
                                id: swatchMa
                                anchors.fill: parent
                                hoverEnabled: true
                                onClicked: {
                                    var c = colorSwatch.modelData.color.toString()
                                    if (colorPickerPopup.mode === "text") {
                                        formatter.setColorOnRange(c, formatter.savedSelectionStart, formatter.savedSelectionEnd)
                                    } else {
                                        popup.textBackgroundColor = c
                                    }
                                    colorPickerPopup.close()
                                }
                            }
                        }
                    }

                    // "Default" stores no colour, so the text follows the theme colour.
                    Rectangle {
                        id: defaultColorChip
                        height: Theme.scaled(22)
                        width: defaultColorLabel.implicitWidth + Theme.scaled(16)
                        radius: Theme.scaled(11)
                        color: "transparent"
                        border.color: defaultColorMa.containsMouse ? Theme.primaryContrastColor : Theme.borderColor
                        border.width: defaultColorMa.containsMouse ? 2 : 1
                        Accessible.role: Accessible.Button
                        Accessible.name: TranslationManager.translate("customEditor.colorDefault", "Default")
                        Accessible.focusable: true
                        Accessible.onPressAction: defaultColorMa.clicked(null)

                        Text {
                            id: defaultColorLabel
                            anchors.centerIn: parent
                            text: TranslationManager.translate("customEditor.colorDefault", "Default")
                            color: Theme.textColor
                            font: Theme.captionFont
                            Accessible.ignored: true
                        }

                        MouseArea {
                            id: defaultColorMa
                            anchors.fill: parent
                            hoverEnabled: true
                            onClicked: {
                                if (colorPickerPopup.mode === "text") {
                                    formatter.clearColorOnRange(formatter.savedSelectionStart,
                                                                formatter.savedSelectionEnd)
                                } else {
                                    popup.textBackgroundColor = ""
                                }
                                colorPickerPopup.close()
                            }
                        }
                    }
                }
            }
        }
    }

    readonly property var _variableItems: [
        { token: "%TEMP%", label: TranslationManager.translate("customeditor.var.temp", "Temp (\u00B0C)") },
        { token: "%STEAM_TEMP%", label: TranslationManager.translate("customeditor.var.steamTemp", "Steam (\u00B0C)") },
        { token: "%PRESSURE%", label: TranslationManager.translate("customeditor.var.pressure", "Pressure (bar)") },
        { token: "%FLOW%", label: TranslationManager.translate("customeditor.var.flow", "Flow (ml/s)") },
        { token: "%WATER%", label: TranslationManager.translate("customeditor.var.water", "Water (%)") },
        { token: "%WATER_ML%", label: TranslationManager.translate("customeditor.var.waterMl", "Water (ml)") },
        { token: "%WEIGHT%", label: TranslationManager.translate("customeditor.var.weight", "Weight (g)") },
        { token: "%SHOT_TIME%", label: TranslationManager.translate("customeditor.var.shotTime", "Shot Time (s)") },
        { token: "%TARGET_WEIGHT%", label: TranslationManager.translate("customeditor.var.targetWeight", "Target Wt (g)") },
        { token: "%VOLUME%", label: TranslationManager.translate("customeditor.var.volume", "Volume (ml)") },
        { token: "%PROFILE%", label: TranslationManager.translate("customeditor.var.profile", "Profile Name") },
        { token: "%STATE%", label: TranslationManager.translate("customeditor.var.state", "Machine State") },
        { token: "%TARGET_TEMP%", label: TranslationManager.translate("customeditor.var.targetTemp", "Target Temp") },
        { token: "%SCALE%", label: TranslationManager.translate("customeditor.var.scale", "Scale Name") },
        { token: "%TIME%", label: TranslationManager.translate("customeditor.var.time", "Time (HH:MM)") },
        { token: "%DATE%", label: TranslationManager.translate("customeditor.var.date", "Date") },
        { token: "%RATIO%", label: TranslationManager.translate("customeditor.var.ratio", "Brew Ratio") },
        { token: "%DOSE%", label: TranslationManager.translate("customeditor.var.dose", "Dose (g)") },
        { token: "%GRIND%", label: TranslationManager.translate("customeditor.var.grind", "Grind Setting") },
        { token: "%RPM%", label: TranslationManager.translate("customeditor.var.rpm", "Grinder RPM") },
        { token: "%GRINDER%", label: TranslationManager.translate("customeditor.var.grinder", "Grinder Model") },
        { token: "%MACHINE_READY%", label: TranslationManager.translate("customeditor.var.machineReady", "Ready/Not ready") },
        { token: "%MACHINE_READY_COLOR%", label: TranslationManager.translate("customeditor.var.readyColor", "Ready Color") },
        { token: "%CONNECTED%", label: TranslationManager.translate("customeditor.var.connected", "Online/Offline") },
        { token: "%CONNECTED_COLOR%", label: TranslationManager.translate("customeditor.var.statusColor", "Status Color") },
        { token: "%DEVICES%", label: TranslationManager.translate("customeditor.var.devices", "Devices") },
        { token: "%MACHINE_CONNECTED%", label: TranslationManager.translate("customeditor.var.machineConnected", "Machine On/Off") },
        { token: "%SCALE_CONNECTED%", label: TranslationManager.translate("customeditor.var.scaleConnected", "Scale On/Off") }
    ]

    signal saved()

    // === Variable picker dialog ===
    SelectionDialog {
        id: variablePickerDialog
        title: TranslationManager.translate("customeditor.label.variables", "Variables")
        options: popup._variableItems.map(function(item) { return item.label })
        onSelected: function(index, value) {
            popup.insertVariable(popup._variableItems[index].token)
        }
    }

    // Action matching helper: "command:loadProfile" matches any "command:loadProfile:<name>"
    function actionMatches(current, target) {
        if (current === target) return true
        if (target === "command:loadProfile") return current.indexOf("command:loadProfile:") === 0
        return false
    }

    function findCurrentActionIndex(gesture, items) {
        var currentAction = ""
        switch (gesture) {
            case "click": currentAction = popup.textAction; break
            case "longpress": currentAction = popup.textLongPressAction; break
            case "doubleclick": currentAction = popup.textDoubleclickAction; break
        }
        for (let i = 0; i < items.length; i++) {
            if (actionMatches(currentAction, items[i].id))
                return i
        }
        return -1
    }

    // === Action picker dialog ===
    SelectionDialog {
        id: actionPickerPopup
        property string gesture: "click"
        property var _actionItems: []

        title: {
            switch (gesture) {
                case "click": return TranslationManager.translate("customeditor.dialog.clickAction", "Click Action")
                case "longpress": return TranslationManager.translate("customeditor.dialog.longPressAction", "Long Press Action")
                case "doubleclick": return TranslationManager.translate("customeditor.dialog.doubleClickAction", "Double Click Action")
                default: return TranslationManager.translate("customeditor.dialog.action", "Action")
            }
        }
        options: _actionItems.map(function(item) { return item.label })
        currentIndex: popup.findCurrentActionIndex(gesture, _actionItems)

        onAboutToShow: _actionItems = LayoutActions.pickerItems(popup.pageContext)

        onSelected: function(index, value) {
            var actionId = _actionItems[index].id
            if (actionId === "command:loadProfile") {
                profilePickerPopup.gesture = gesture
                profilePickerPopup.open()
                return
            }
            switch (gesture) {
                case "click": popup.textAction = actionId; break
                case "longpress": popup.textLongPressAction = actionId; break
                case "doubleclick": popup.textDoubleclickAction = actionId; break
            }
        }
    }

    // Profile picker sub-dialog (opened when "Load Profile..." is selected)
    SelectionDialog {
        id: profilePickerPopup
        property string gesture: "click"
        property var _profiles: []

        title: TranslationManager.translate("customaction.command.loadProfile", "Load Profile")
        options: _profiles.map(function(p) { return p.title })
        currentIndex: {
            var currentAction = ""
            switch (gesture) {
                case "click": currentAction = popup.textAction; break
                case "longpress": currentAction = popup.textLongPressAction; break
                case "doubleclick": currentAction = popup.textDoubleclickAction; break
            }
            for (let i = 0; i < _profiles.length; i++) {
                if (currentAction === "command:loadProfile:" + _profiles[i].fileName)
                    return i
            }
            return -1
        }

        onAboutToShow: {
            var profiles = ProfileService.availableProfiles
            var items = []
            for (let i = 0; i < profiles.length; i++)
                items.push({ title: profiles[i].title, fileName: profiles[i].name })
            _profiles = items
        }

        onSelected: function(index, value) {
            var actionId = "command:loadProfile:" + _profiles[index].fileName
            switch (gesture) {
                case "click": popup.textAction = actionId; break
                case "longpress": popup.textLongPressAction = actionId; break
                case "doubleclick": popup.textDoubleclickAction = actionId; break
            }
        }
    }

}
