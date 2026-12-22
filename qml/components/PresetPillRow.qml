// Delegates declare their model roles as `required property`, so ids from this file resolve
// statically inside the nested Repeaters instead of as unchecked unqualified access.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Effects
import Decenza
import "layout/PillFit.js" as PillFit

FocusScope {
    id: root

    property var presets: []
    property int selectedIndex: -1
    property int focusedIndex: 0  // Keyboard nav
    property real maxWidth: Math.min(Theme.scaled(825), parent ? parent.width - Theme.scaled(24) : Theme.scaled(825))
    property bool supportLongPress: false
    property var pillSuffixFn: null  // Optional: function(preset, index) => string suffix appended to pill text (e.g. " (125g)")
    property int pillSuffixVersion: 0  // Increment from outside to force pill text refresh without full layout recalc
    property real pillSuffixMaxWidth: 0  // Reserve extra horizontal space per pill for the suffix
    property var pillLabelFn: null  // Optional: function(preset, name) => transformed base label (e.g. append " Pitcher")
    // Marks the selected pill unsaved. Bound by callers that have dirty state, e.g.
    // ProfileManager.profileModified for the espresso row.
    property bool modified: false
    // When modified, format as "Name (modified)" for read-only presets; otherwise "*Name".
    property bool modifiedIsReadOnly: false
    // Optional per-preset `icon` url (colorized to match the text) and `photo` url (a cached
    // bag photo, drawn between the icon and the label).
    readonly property real pillIconSize: Theme.scaled(PillFit.iconSize)
    readonly property real pillPhotoSize: Theme.scaled(PillFit.photoSize)
    // Drawn OUTSIDE the pill, so it never changes what fits on the label (#1673).
    readonly property real selectionRingWidth: Theme.scaled(PillFit.selectionRing)
    // Room for the outward selection and focus rings: some hosts clip to implicitHeight
    // (IdlePage's inline preset-row Item does), which would cut off the rings' top and bottom.
    readonly property real ringOutset: selectionRingWidth + Theme.focusMargin

    // Optional pagination (add-idle-pill-pagination): the caller passes a windowed slice as
    // `presets` plus the page metadata, and re-windows on pageChangeRequested.
    property int pageCount: 1
    property int pageIndex: 0
    // Callers set context ("Previous recipes").
    property string prevPageAccessibleName: TranslationManager.translate("presets.pagination.previous", "Previous")
    property string nextPageAccessibleName: TranslationManager.translate("presets.pagination.next", "Next")

    readonly property real effectiveMaxWidth: {
        var parentW = parent ? parent.width : 0
        if (parentW > 0 && maxWidth > 0) {
            return Math.min(maxWidth, parentW)
        }
        return maxWidth > 0 ? maxWidth : Theme.scaled(825)
    }

    // Symmetric, so the pills do not shift as an end arrow appears or disappears.
    readonly property real arrowGutter: pageCount > 1 ? Theme.scaled(PillFit.arrowGutter) : 0
    // ringOutset on both sides too, or a selected end pill's ring is clipped by hosts that
    // clip to this width.
    readonly property real pillsAvailableWidth:
        Math.max(0, effectiveMaxWidth - 2 * arrowGutter - 2 * ringOutset)

    implicitHeight: contentColumn.implicitHeight + 2 * ringOutset
    implicitWidth: effectiveMaxWidth
    width: effectiveMaxWidth

    activeFocusOnTab: true

    Keys.onLeftPressed: {
        if (focusedIndex > 0) {
            focusedIndex--
            announceCurrentPill()
        } else if (pageCount > 1 && pageIndex > 0) {
            // Land on the last pill of the previous page.
            pageChangeRequested(-1)
            focusedIndex = Math.max(0, presets.length - 1)
            announcePage()
        } else {
            announceCurrentPill()  // at the edge, no page to turn — re-announce
        }
    }
    Keys.onRightPressed: {
        if (focusedIndex < presets.length - 1) {
            focusedIndex++
            announceCurrentPill()
        } else if (pageCount > 1 && pageIndex < pageCount - 1) {
            pageChangeRequested(1)
            focusedIndex = 0
            announcePage()
        } else {
            announceCurrentPill()  // at the edge, no page to turn — re-announce
        }
    }
    Keys.onReturnPressed: presetSelected(focusedIndex)
    Keys.onEnterPressed: presetSelected(focusedIndex)
    Keys.onSpacePressed: presetSelected(focusedIndex)

    onActiveFocusChanged: {
        if (activeFocus) announceCurrentPill()
    }

    function announceCurrentPill() {
        if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled && presets.length > 0) {
            // pillLayoutName, so this matches what a tap announces (pillLabelFn's transform).
            let name = pillLayoutName(focusedIndex)
            let modifiedText = (root.modified && focusedIndex === selectedIndex) ? ", " + TranslationManager.translate("presets.unsaved", "unsaved changes") : ""
            let status = focusedIndex === selectedIndex ? ", " + TranslationManager.translate("presets.selected", "selected") : ""
            let hint = (presets[focusedIndex] && presets[focusedIndex].stateHint)
                ? ", " + presets[focusedIndex].stateHint : ""
            AccessibilityManager.announce(name + modifiedText + status + hint)
        }
    }

    // Base name for layout (no live suffix — avoids layout recalc on every scale tick)
    function pillLayoutName(index) {
        // Callbacks get the PRESET, not the index: a Settings lookup re-parses the whole
        // preset blob, on a path pillSuffixVersion drives ~10 Hz with a scale connected.
        var preset = presets[index]
        var name = preset ? (preset.name || "") : ""
        if (pillLabelFn) name = pillLabelFn(preset, name)
        if (modified && index === selectedIndex) {
            name = modifiedIsReadOnly
                ? name + " " + TranslationManager.translate("presets.modified", "(modified)")
                : "*" + name
        }
        return name
    }

    // Includes the live suffix. Reads pillSuffixVersion so bindings re-evaluate when the
    // parent increments it.
    function pillDisplayName(index) {
        var _ = pillSuffixVersion
        var name = pillLayoutName(index)
        if (pillSuffixFn) {
            let suffix = pillSuffixFn(presets[index], index)
            if (suffix) name = name + suffix
        }
        return name
    }

    readonly property real pillSpacing: Theme.scaled(PillFit.spacing)
    readonly property real pillPadding: Theme.scaled(PillFit.pillPadding)  // Horizontal

    // Populated by applyRows(), not a binding
    property var rowsModel: []

    signal pageChangeRequested(int delta)  // -1 or +1
    signal presetSelected(int index)
    signal presetLongPressed(int index)

    TextMetrics {
        id: textMetrics
        font.pixelSize: Theme.scaled(PillFit.fontSize)
        font.bold: true
    }

    function measureTextWidth(text) {
        textMetrics.text = text
        return textMetrics.width
    }

    // Deferred so Repeater delegates are not destroyed mid signal-handler chain; Qt.callLater
    // coalesces repeat requests for the same function (qqmldelayedcallqueue.cpp:115-121).
    function scheduleRecalc(): void { Qt.callLater(root.applyRows) }
    function applyRows(): void { root.rowsModel = root.calculateRows() }
    onPresetsChanged: scheduleRecalc()
    onPillsAvailableWidthChanged: scheduleRecalc()
    onPillSuffixFnChanged: scheduleRecalc()
    onPillLabelFnChanged: scheduleRecalc()
    // "*Name" / " (modified)" change pill widths.
    onModifiedChanged: scheduleRecalc()
    onModifiedIsReadOnlyChanged: scheduleRecalc()
    Component.onCompleted: scheduleRecalc()

    // Group presets into rows, balanced BY WIDTH rather than count
    function calculateRows() {
        if (presets.length === 0) return []

        var availableWidth = pillsAvailableWidth
        if (availableWidth <= 0) {
            // Width not yet determined; onPillsAvailableWidthChanged recalculates
            return []
        }

        // Layout name plus pillSuffixMaxWidth, so the live suffix never re-flows the rows
        var pillWidths = []
        var totalWidth = 0
        for (let i = 0; i < presets.length; i++) {
            let textWidth = measureTextWidth(pillLayoutName(i)) + (pillSuffixFn ? pillSuffixMaxWidth : 0)
            let pillWidth = PillFit.pillWidth(textWidth, presets[i], Theme.scale)
            pillWidths.push(pillWidth)
            totalWidth += pillWidth
        }
        totalWidth += (presets.length - 1) * pillSpacing

        if (totalWidth <= availableWidth) {
            let singleRow = []
            for (let i = 0; i < presets.length; i++) {
                singleRow.push({index: i, preset: presets[i], width: pillWidths[i]})
            }
            return [singleRow]
        }

        var numRows = Math.ceil(totalWidth / availableWidth)
        var targetRowWidth = totalWidth / numRows

        var rows = []
        var currentRow = []
        var currentRowWidth = 0

        for (let i = 0; i < presets.length; i++) {
            let pillWidth = pillWidths[i]
            let spacingNeeded = currentRow.length > 0 ? pillSpacing : 0
            let widthIfAdded = currentRowWidth + spacingNeeded + pillWidth

            let remainingPills = presets.length - i
            let remainingRows = numRows - rows.length
            let shouldStartNewRow = false

            if (currentRow.length > 0 && widthIfAdded > availableWidth) {
                shouldStartNewRow = true
            } else if (currentRow.length > 0 && currentRowWidth >= targetRowWidth * 0.9 && remainingPills >= remainingRows) {
                shouldStartNewRow = true
            }

            if (shouldStartNewRow) {
                rows.push(currentRow)
                currentRow = []
                currentRowWidth = 0
                spacingNeeded = 0

                // Re-target the remaining rows
                let remainingWidth = 0
                for (let j = i; j < presets.length; j++) {
                    remainingWidth += pillWidths[j]
                    if (j > i) remainingWidth += pillSpacing
                }
                remainingRows = numRows - rows.length
                if (remainingRows > 0) {
                    targetRowWidth = remainingWidth / remainingRows
                }
            }

            currentRow.push({index: i, preset: presets[i], width: pillWidth})
            currentRowWidth += spacingNeeded + pillWidth
        }

        if (currentRow.length > 0) {
            rows.push(currentRow)
        }

        return rows
    }

    // Callers re-window synchronously inside pageChangeRequested, so the new pageIndex and
    // `presets` are already in effect here.
    function announcePage() {
        if (typeof AccessibilityManager === "undefined" || AccessibilityManager === null || !AccessibilityManager.enabled) return
        var msg = TranslationManager.translate("presets.pagination.pagePosition", "Page %1 of %2")
                    .replace("%1", (pageIndex + 1)).replace("%2", pageCount)
        if (presets.length > 0) {
            let names = []
            for (let i = 0; i < presets.length; ++i) names.push(pillLayoutName(i))
            msg += ": " + names.join(", ")
        }
        AccessibilityManager.announce(msg)
    }

    Rectangle {
        id: prevArrowButton
        visible: root.pageCount > 1 && root.pageIndex > 0
        anchors.left: parent.left
        anchors.verticalCenter: contentColumn.verticalCenter
        width: root.arrowGutter
        height: Theme.scaled(50)
        radius: Theme.scaled(10)
        color: prevArrowArea.pressed ? Theme.surfaceColor : "transparent"
        Accessible.ignored: true

        Image {
            anchors.centerIn: parent
            source: "qrc:/icons/ArrowLeft.svg"
            sourceSize.width: root.pillIconSize
            sourceSize.height: root.pillIconSize
            fillMode: Image.PreserveAspectFit
            Accessible.ignored: true
            layer.enabled: true
            layer.smooth: true
            layer.effect: MultiEffect {
                colorization: 1.0
                colorizationColor: Theme.iconColor
            }
        }

        AccessibleMouseArea {
            id: prevArrowArea
            anchors.fill: parent
            accessibleName: root.prevPageAccessibleName
            accessibleItem: parent
            onAccessibleClicked: {
                root.pageChangeRequested(-1)
                root.announcePage()
            }
        }
    }

    Rectangle {
        id: nextArrowButton
        visible: root.pageCount > 1 && root.pageIndex < root.pageCount - 1
        anchors.right: parent.right
        anchors.verticalCenter: contentColumn.verticalCenter
        width: root.arrowGutter
        height: Theme.scaled(50)
        radius: Theme.scaled(10)
        color: nextArrowArea.pressed ? Theme.surfaceColor : "transparent"
        Accessible.ignored: true

        Image {
            anchors.centerIn: parent
            source: "qrc:/icons/ArrowLeft.svg"
            sourceSize.width: root.pillIconSize
            sourceSize.height: root.pillIconSize
            fillMode: Image.PreserveAspectFit
            rotation: 180
            Accessible.ignored: true
            layer.enabled: true
            layer.smooth: true
            layer.effect: MultiEffect {
                colorization: 1.0
                colorizationColor: Theme.iconColor
            }
        }

        AccessibleMouseArea {
            id: nextArrowArea
            anchors.fill: parent
            accessibleName: root.nextPageAccessibleName
            accessibleItem: parent
            onAccessibleClicked: {
                root.pageChangeRequested(1)
                root.announcePage()
            }
        }
    }

    Column {
        id: contentColumn
        anchors.horizontalCenter: parent.horizontalCenter
        y: root.ringOutset
        spacing: Theme.scaled(8)

        Repeater {
            model: root.rowsModel

            Row {
                id: pillRow

                // An array of pill entries from calculateRows().
                required property var modelData

                anchors.horizontalCenter: parent.horizontalCenter
                spacing: root.pillSpacing

                Repeater {
                    model: pillRow.modelData

                    Rectangle {
                        id: pill

                        // { index, preset, width }
                        required property var modelData

                        property bool isSelected: pill.modelData.index === root.selectedIndex
                        property bool isFocused: root.activeFocus && pill.modelData.index === root.focusedIndex
                        // e.g. a steam "Off" preset that stops heating instead of setting a temp/time.
                        property bool isDisabled: pill.modelData && pill.modelData.preset && pill.modelData.preset.disabled === true
                        // From the settled fill, not pill.color, which animates.
                        readonly property color contentColor: !isSelected ? Theme.textColor
                            : Theme.textOnFill(isDisabled ? Theme.textSecondaryColor : Theme.primaryColor)
                        // e.g. a stale recipe whose linked bag is finished: faded but fully
                        // tappable (recipe-bag-lifecycle). `stateHint` gives screen readers the reason.
                        property bool isDimmed: pill.modelData && pill.modelData.preset && pill.modelData.preset.dimmed === true
                        property string stateHint: (pill.modelData && pill.modelData.preset && pill.modelData.preset.stateHint) || ""

                        width: pillContent.implicitWidth + root.pillPadding
                        height: Theme.scaled(50)
                        radius: Theme.scaled(10)
                        // 0.99 so the translucent scrim blends over a background image. See
                        // docs/CLAUDE_MD/QML_GOTCHAS.md "Translucent element renders opaque".
                        opacity: isDimmed
                            ? 0.55
                            : (Theme.glassChrome ? 0.99 : 1.0)

                        color: isSelected
                            ? (isDisabled ? Theme.textSecondaryColor : Theme.primaryColor)
                            : Theme.insetBackgroundColor
                        border.color: isSelected && !isDisabled ? Theme.primaryColor : Theme.textSecondaryColor
                        border.width: 1

                        // AccessibleTapHandler is the accessible element
                        Accessible.ignored: true

                        Behavior on color { ColorAnimation { duration: 150 } }

                        // Selection ring, matching the active action-button highlight. Outside the pill:
                        // a Rectangle border paints INWARD, stealing 3px of label space (#1673).
                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: -root.selectionRingWidth
                            visible: pill.isSelected && !pill.isDisabled
                            color: "transparent"
                            border.width: root.selectionRingWidth
                            border.color: Settings.theme.isDarkMode ? Qt.lighter(pill.color, 1.6) : Qt.darker(pill.color, 1.5)
                            radius: parent.radius + root.selectionRingWidth
                        }

                        // Focus ring, outside the selection ring: declared later, at equal margins
                        // it would paint over it.
                        Rectangle {
                            readonly property real focusOutset:
                                Theme.focusMargin + ((pill.isSelected && !pill.isDisabled) ? root.selectionRingWidth : 0)
                            anchors.fill: parent
                            anchors.margins: -focusOutset
                            visible: pill.isFocused
                            color: "transparent"
                            border.width: Theme.focusBorderWidth
                            border.color: Theme.focusColor
                            radius: parent.radius + focusOutset
                        }

                        Row {
                            id: pillContent
                            anchors.centerIn: parent
                            spacing: Theme.scaled(PillFit.contentGap)
                            Image {
                                visible: !!(pill.modelData.preset && pill.modelData.preset.icon)
                                anchors.verticalCenter: parent.verticalCenter
                                source: (pill.modelData.preset && pill.modelData.preset.icon) || ""
                                sourceSize.width: root.pillIconSize
                                sourceSize.height: root.pillIconSize
                                fillMode: Image.PreserveAspectFit
                                Accessible.ignored: true
                                layer.enabled: true
                                layer.smooth: true
                                layer.effect: MultiEffect {
                                    colorization: 1.0
                                    colorizationColor: pill.contentColor
                                }
                            }
                            Rectangle {
                                visible: !!(pill.modelData.preset && pill.modelData.preset.photo)
                                anchors.verticalCenter: parent.verticalCenter
                                width: root.pillPhotoSize
                                height: root.pillPhotoSize
                                radius: Theme.scaled(4)
                                color: Theme.backgroundColor
                                border.color: Theme.borderColor
                                border.width: 1
                                Accessible.ignored: true
                                Image {
                                    anchors.fill: parent
                                    anchors.margins: 1
                                    source: (pill.modelData.preset && pill.modelData.preset.photo) || ""
                                    sourceSize.width: root.pillPhotoSize * 2
                                    sourceSize.height: root.pillPhotoSize * 2
                                    fillMode: Image.PreserveAspectCrop
                                    asynchronous: true
                                    // A replaced bag photo keeps its URL; the pixmap cache would
                                    // serve the old pixels (qquickpixmapcache.cpp:1917).
                                    cache: false
                                    Accessible.ignored: true
                                }
                            }
                            Text {
                                id: pillText
                                anchors.verticalCenter: parent.verticalCenter
                                text: root.pillDisplayName(pill.modelData.index)
                                color: pill.contentColor
                                font.pixelSize: Theme.scaled(PillFit.fontSize)
                                font.bold: true
                                Accessible.ignored: true
                            }
                        }

                        // TapHandler avoids Flickable conflicts
                        AccessibleTapHandler {
                            anchors.fill: parent
                            supportLongPress: root.supportLongPress

                            accessibleName: {
                                if (!pill.modelData || !pill.modelData.preset) return ""
                                var name = root.pillDisplayName(pill.modelData.index)
                                var modifiedText = (root.modified && pill.modelData.index === root.selectedIndex) ? ", " + TranslationManager.translate("presets.unsaved", "unsaved changes") : ""
                                var status = pill.modelData.index === root.selectedIndex ? ", " + TranslationManager.translate("presets.selected", "selected") : ""
                                var hint = pill.stateHint !== "" ? ", " + pill.stateHint : ""
                                return name + modifiedText + status + hint
                            }
                            accessibleItem: pill

                            onAccessibleClicked: {
                                if (!pill.modelData || !pill.modelData.preset) return
                                // pillDisplayName reads the LIVE presets with this row's index, which
                                // can be stale after a delete/reorder until the rowsModel rebuild —
                                // hence the snapshot-name fallback.
                                if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled) {
                                    let announceName = root.pillDisplayName(pill.modelData.index) || pill.modelData.preset.name
                                    AccessibilityManager.announce(announceName + " " + TranslationManager.translate("presetPill.selected", "selected"))
                                }
                                root.presetSelected(pill.modelData.index)
                            }

                            onAccessibleLongPressed: {
                                if (!pill.modelData || !pill.modelData.preset) return
                                root.presetLongPressed(pill.modelData.index)
                            }
                        }
                    }
                }
            }
        }
    }
}
