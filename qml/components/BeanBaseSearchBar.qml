// The results delegate reads this file's ids. It must keep `modelData` required, or
// Bound stops role injection and every row renders blank at RUNTIME, silently.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza
import "TapFocus.js" as TapFocus

// Bean Base autocomplete via BeanUiService. Debounce and cache live in C++, so every
// keystroke may call search(). Presentational: the parent applies the selected entry
// and stores the link.
Item {
    id: root

    // Parent-driven. Typing while linked emits unlinkRequested().
    property bool linked: false
    property string linkedLabel: ""
    property string linkedUrl: ""

    property bool searchEnabled: true

    property alias textField: searchInput  // For KeyboardAwareContainer registration

    // "idle" | "loading" | "error"; errorToken carries the C++ status token.
    property string searchState: "idle"
    property string errorToken: ""
    property var results: []
    property bool reviewingScan: false

    function openScanReview() {
        if (visible && reviewingScan && !linked && results.length > 0)
            resultsDialog.open()
    }
    function showScanMatches(entries) {
        resultsPopup.close()
        _pendingQuery = ""
        _openOnResult = false
        searchState = "idle"
        reviewingScan = true
        results = entries
        if (!entries.length) resultsDialog.close()
    }

    // A Qt Popup can't trap screen-reader focus, so in this mode results go through
    // a SelectionDialog opened from a labelled button (as in SuggestionField).
    readonly property bool _accessibilityMode: typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled

    implicitHeight: headerRow.height + Theme.scaled(2) + searchInput.height
        + (a11yResultsButton.visible ? a11yResultsButton.height + Theme.scaled(4) : 0)

    // Stale-result guard.
    property string _pendingQuery: ""
    // Suppresses unlink-on-edit while text is set programmatically.
    property bool _settingTextProgrammatically: false

    function _setInputText(t) {
        _settingTextProgrammatically = true
        searchInput.text = t
        _settingTextProgrammatically = false
    }

    // Seeds the input without searching.
    function prefill(q) {
        if (linked) return
        _setInputText(q)
    }

    // prefillAndSearch: the results popup opens on arrival even while the field
    // is unfocused.
    property bool _openOnResult: false

    signal queryEdited()
    signal entrySelected(var entry)
    signal unlinkRequested()
    function prefillAndSearch(q) {
        if (linked) return
        _setInputText(q)
        const t = q.trim()
        if (t.length < 2) return
        _pendingQuery = t.toLowerCase()
        searchState = "loading"
        _openOnResult = true
        BeanUiService.search(t)
    }

    // These can fire during teardown (popping the page re-evaluates `linked`), when
    // the JS method table is already gone and _setInputText throws "is not a function".
    onLinkedChanged: {
        if (typeof _setInputText !== "function") return  // teardown
        if (linked) {
            resultsPopup.close()
            _setInputText(linkedLabel)
        } else if (!searchInput.activeFocus) {
            _setInputText("")
        }
    }
    onLinkedLabelChanged: if (linked && typeof _setInputText === "function") _setInputText(linkedLabel)
    Component.onCompleted: if (linked) _setInputText(linkedLabel)
    onVisibleChanged: {
        if (!visible) {
            resultsPopup.close()
            resultsDialog.close()
            reviewingScan = false
            results = []
            _pendingQuery = ""
            _openOnResult = false
            searchState = "idle"
        }
    }

    // Header: label + linked indicator / actions
    RowLayout {
        id: headerRow
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        spacing: Theme.scaled(8)

        Text {
            text: TranslationManager.translate("beaninfo.beanbase.searchTitle", "Search Loffee Labs Bean Base")
            color: Theme.textSecondaryColor
            font.pixelSize: Theme.scaled(12)
        }

        Item { Layout.fillWidth: true }

        Text {
            id: linkedIndicator
            visible: root.linked
            text: TranslationManager.translate("beaninfo.beanbase.linked", "Linked")
            color: Theme.successColor
            font.pixelSize: Theme.scaled(12)
            font.bold: true
            Accessible.ignored: true  // status conveyed by the unlink/view buttons
        }

        Text {
            id: unlinkButton
            visible: root.linked
            text: TranslationManager.translate("beaninfo.beanbase.unlink", "Unlink")
            color: Theme.primaryTextColor
            font.pixelSize: Theme.scaled(12)
            Accessible.ignored: true  // accessibleItem; node carried by AccessibleMouseArea

            AccessibleMouseArea {
                anchors.fill: parent
                anchors.margins: -Theme.scaled(6)  // Bigger touch target
                accessibleName: TranslationManager.translate("beaninfo.beanbase.unlinkAccessible", "Unlink bean from Bean Base")
                accessibleItem: unlinkButton
                onAccessibleClicked: {
                    root.unlinkRequested()
                    root._setInputText("")
                }
            }
        }

        Text {
            id: openLinkButton
            visible: root.linked && root.linkedUrl.length > 0
            text: TranslationManager.translate("beaninfo.beanbase.openUrl", "View at roaster")
            color: Theme.primaryTextColor
            font.pixelSize: Theme.scaled(12)
            Accessible.ignored: true  // accessibleItem; node carried by AccessibleMouseArea

            AccessibleMouseArea {
                anchors.fill: parent
                anchors.margins: -Theme.scaled(6)
                accessibleName: TranslationManager.translate("beaninfo.beanbase.openUrlAccessible", "View bean at roaster website. Opens web browser")
                accessibleItem: openLinkButton
                onAccessibleClicked: Qt.openUrlExternally(root.linkedUrl)
            }
        }
    }

    StyledTextField {
        id: searchInput
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: headerRow.bottom
        anchors.topMargin: Theme.scaled(2)
        height: Theme.scaled(48)
        enabled: root.searchEnabled
        opacity: root.searchEnabled ? 1.0 : 0.6
        placeholder: TranslationManager.translate("beaninfo.beanbase.placeholder", "Search by roaster or bean name")
        accessibleName: TranslationManager.translate("beaninfo.beanbase.searchTitle", "Search Loffee Labs Bean Base")
        inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
        rightPadding: Theme.scaled(44)

        // displayText includes IME preedit, so this fires per keystroke on Android
        // (SuggestionField).
        onDisplayTextChanged: {
            if (root._settingTextProgrammatically) return
            if (!activeFocus) return

            root.reviewingScan = false
            root.queryEdited()
            if (root.linked) root.unlinkRequested()

            const q = displayText.trim()
            if (q.length < 2) {
                resultsPopup.close()
                root.searchState = "idle"
                return
            }
            root._pendingQuery = q.toLowerCase()
            root.searchState = "loading"
            BeanUiService.search(q)
        }

        onActiveFocusChanged: {
            if (!activeFocus) Qt.callLater(function() {
                if (!searchInput.activeFocus) resultsPopup.close()
            })
        }

        Keys.onEscapePressed: { resultsPopup.close(); focus = false }

        BusyIndicator {
            anchors.right: parent.right
            anchors.rightMargin: Theme.scaled(8)
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.scaled(24)
            height: Theme.scaled(24)
            running: root.searchState === "loading"
            visible: running
            Accessible.ignored: true
        }
    }

    Connections {
        target: BeanUiService

        function onSearchResults(query, entries) {
            // C++ aborts superseded requests, but a response can still race the
            // next keystroke.
            if (!root.visible || query.toLowerCase() !== root._pendingQuery) return
            root.results = entries
            root.searchState = "idle"
            // Open even when empty: the no-matches message lives in the popup.
            if (searchInput.activeFocus || root._openOnResult) {
                root._openOnResult = false
                if (root._accessibilityMode) {
                    if (entries.length > 0)
                        AccessibilityManager.announce(entries.length + " "
                            + TranslationManager.translate("beaninfo.beanbase.resultsAvailable", "bean results available"))
                } else {
                    resultsPopup.open()
                }
            }
        }

        function onSearchFailed(query, status) {
            if (!root.visible || query.toLowerCase() !== root._pendingQuery) return
            // A newer query (possibly another consumer's) replaced this one.
            if (status === "superseded") {
                root.searchState = "idle"
                return
            }
            root.results = []
            root.errorToken = status
            root.searchState = "error"
            if (searchInput.activeFocus && !root._accessibilityMode) resultsPopup.open()
        }
    }

    Popup {
        id: resultsPopup
        x: searchInput.x
        y: searchInput.y + searchInput.height
        width: searchInput.width
        implicitHeight: Math.min(resultsList.contentHeight + Theme.scaled(2), Theme.scaled(280))
        padding: 1
        closePolicy: Popup.CloseOnPressOutside

        background: Rectangle {
            color: Theme.surfaceColor
            border.color: Theme.borderColor
            radius: Theme.scaled(4)
        }

        contentItem: ListView {
            id: resultsList
            clip: true
            model: root.searchState === "error" ? [] : root.results

            delegate: ItemDelegate {
                id: resultDelegate
                required property var modelData

                width: resultsList.width
                height: Theme.scaled(48)

                property var entry: resultDelegate.modelData

                contentItem: RowLayout {
                    spacing: Theme.scaled(8)

                    Text {
                        Layout.fillWidth: true
                        // Visualizer's format: "RoastName (Roaster)"
                        text: resultDelegate.entry.roastName + " (" + resultDelegate.entry.roasterName + ")"
                              + (resultDelegate.entry.soldout ? " — " + TranslationManager.translate("beaninfo.beanbase.soldout", "sold out") : "")
                        color: resultDelegate.entry.soldout ? Theme.textSecondaryColor : Theme.textColor
                        font.pixelSize: Theme.scaled(16)
                        elide: Text.ElideRight
                        verticalAlignment: Text.AlignVCenter
                        leftPadding: Theme.scaled(12)
                    }

                    // Source chip, as in the Change Beans search
                    Rectangle {
                        Layout.alignment: Qt.AlignVCenter
                        Layout.rightMargin: Theme.scaled(10)
                        implicitWidth: chipLabel.implicitWidth + Theme.scaled(16)
                        implicitHeight: chipLabel.implicitHeight + Theme.scaled(8)
                        radius: height / 2
                        color: Theme.backgroundColor
                        border.width: 1
                        border.color: Theme.textSecondaryColor

                        Text {
                            id: chipLabel
                            anchors.centerIn: parent
                            text: TranslationManager.translate("changebeans.source.beanbase", "Bean Base")
                            font: Theme.captionFont
                            color: Theme.textSecondaryColor
                        }
                    }
                }

                background: Rectangle {
                    color: resultDelegate.hovered ? Theme.primaryColor : "transparent"
                    opacity: resultDelegate.hovered ? 0.2 : 1
                }

                Accessible.role: Accessible.Button
                Accessible.name: resultDelegate.entry.roastName + ", " + resultDelegate.entry.roasterName
                Accessible.focusable: true
                Accessible.onPressAction: resultDelegate.clicked()

                onClicked: {
                    resultsPopup.close()
                    TapFocus.leaveField(function() {
                        root.forceActiveFocus()
                        Keyboard.hide()
                    })
                    root.entrySelected(resultDelegate.entry)
                }
            }

            // Empty / error states
            Text {
                // `parent` here is the ListView's contentItem, not the ListView
                // (qquickflickable.cpp:2476, 6.12.1), and it is zero-high exactly when the list is
                // empty -- centring on it put this message half above the clipped top edge.
                anchors.horizontalCenter: parent.horizontalCenter
                y: (resultsList.height - height) / 2
                width: resultsList.width - Theme.scaled(24)
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                visible: resultsList.count === 0
                color: Theme.textSecondaryColor
                font.pixelSize: Theme.scaled(14)
                text: {
                    if (root.searchState === "error") {
                        // "parse" is markup drift; anything else reads as unreachable.
                        if (root.errorToken === "parse")
                            return TranslationManager.translate("beaninfo.beanbase.errorParse", "Bean search is temporarily unavailable")
                        return TranslationManager.translate("beaninfo.beanbase.errorNetwork", "Could not reach the bean database")
                    }
                    return TranslationManager.translate("beaninfo.beanbase.noMatches", "No matches — your bean may not be in the community database yet")
                }
            }
        }
    }

    // --- Accessibility path (screen reader active) ---
    AccessibleButton {
        id: a11yResultsButton
        visible: (root._accessibilityMode || root.reviewingScan) && root.results.length > 0 && !root.linked
        anchors.left: searchInput.left
        anchors.right: searchInput.right
        anchors.top: searchInput.bottom
        anchors.topMargin: Theme.scaled(4)
        height: Theme.scaled(44)
        text: root.reviewingScan
            ? TranslationManager.translate("scan.matches", "Review Bean Base matches (%1)").arg(root.results.length)
            : TranslationManager.translate("beaninfo.beanbase.openResults", "Show bean results")
        accessibleName: root.results.length + " "
            + TranslationManager.translate("beaninfo.beanbase.resultsAvailable", "bean results available")
        onClicked: resultsDialog.open()
    }

    SelectionDialog {
        id: resultsDialog
        title: TranslationManager.translate("beaninfo.beanbase.resultsTitle", "Bean Base results")
        options: root.results.map(function(r) {
            return r.roastName + " (" + r.roasterName + ")"
                + (r.soldout ? " — " + TranslationManager.translate("beaninfo.beanbase.soldout", "sold out") : "")
        })
        emptyStateText: TranslationManager.translate("beaninfo.beanbase.noMatches", "No matches — your bean may not be in the community database yet")
        onSelected: function(index, value) {
            var entry = root.results[index]
            if (entry) {
                root.entrySelected(entry)
                Qt.callLater(function() {
                    root.forceActiveFocus()
                    Keyboard.hide()
                })
            }
        }
    }
}
