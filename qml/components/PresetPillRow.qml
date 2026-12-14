// Delegates below declare their model roles with `required property` rather than
// taking them from an injected delegate context, so ids from this file (root, pill)
// resolve statically inside the nested Repeater components instead of being looked
// up at runtime. Without the pragma every such reference is an unqualified access:
// it works, but nothing checks it, which is the whole point of the QML gate.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Effects
import Decenza
import "layout/PillFit.js" as PillFit

FocusScope {
    id: root

    property var presets: []
    property int selectedIndex: -1
    property int focusedIndex: 0  // Currently focused pill for keyboard nav
    property real maxWidth: Math.min(Theme.scaled(825), parent ? parent.width - Theme.scaled(24) : Theme.scaled(825))  // Clamp to parent width with margins
    property bool supportLongPress: false  // Enable long-press on pills
    property var pillSuffixFn: null  // Optional: function(preset, index) => string suffix appended to pill text (e.g. " (125g)")
    property int pillSuffixVersion: 0  // Increment from outside to force pill text refresh without full layout recalc
    property real pillSuffixMaxWidth: 0  // Reserve extra horizontal space per pill for the suffix
    property var pillLabelFn: null  // Optional: function(preset, name) => transformed base label (e.g. append " Pitcher")
    // When true AND a pill is selected, append an "unsaved" marker to that pill.
    // Callers opt in by binding this to their own dirty state — e.g.
    // ProfileManager.profileModified for the espresso row. Rows that have no
    // dirty-state concept (steam / flush / hot water / beans) leave this at the
    // default false. (The beans row lost its dirty state when bags replaced
    // presets — bag edits write through, so there is nothing unsaved.)
    property bool modified: false
    // When modified, format as "Name (modified)" for read-only presets; otherwise "*Name".
    property bool modifiedIsReadOnly: false
    // Optional per-preset `icon` url (the recipe pills' drink-type icon,
    // colorized to match the text) and `photo` url (a cached bag photo, drawn
    // between the icon and the label). Pill widths come from PillFit.pillWidth.
    readonly property real pillIconSize: Theme.scaled(PillFit.iconSize)
    readonly property real pillPhotoSize: Theme.scaled(PillFit.photoSize)
    // Width of the selected-pill ring. It is drawn OUTSIDE the pill, so it costs
    // no interior space and never changes what fits on the label (#1673).
    readonly property real selectionRingWidth: Theme.scaled(PillFit.selectionRing)
    // Vertical breathing room the OUTWARD rings need. The row's hosts size
    // themselves to implicitHeight and some of them clip to it (IdlePage's
    // inline preset-row Item does), so without this allowance the top and
    // bottom bands of an outward ring are clipped away and the ring reads as
    // two loose vertical bars. Covers the selection ring and, nested outside
    // it, the focus ring.
    readonly property real ringOutset: selectionRingWidth + Theme.focusMargin

    // Optional pagination (add-idle-pill-pagination). Opt-in: a caller that owns a
    // longer list passes a windowed slice as `presets` plus the page metadata, and
    // reacts to pageChangeRequested by re-windowing. Defaults keep every existing
    // (non-paginated) row untouched — pageCount 1 → no arrows, no reserved gutter.
    property int pageCount: 1
    property int pageIndex: 0
    // Screen-reader names for the arrows; callers set context ("Previous recipes").
    property string prevPageAccessibleName: TranslationManager.translate("presets.pagination.previous", "Previous")
    property string nextPageAccessibleName: TranslationManager.translate("presets.pagination.next", "Next")

    // Effective max width - ensures we never exceed parent width even if maxWidth is larger
    readonly property real effectiveMaxWidth: {
        var parentW = parent ? parent.width : 0
        if (parentW > 0 && maxWidth > 0) {
            return Math.min(maxWidth, parentW)
        }
        return maxWidth > 0 ? maxWidth : Theme.scaled(825)
    }

    // When paginating, reserve a symmetric gutter on both sides for the arrows so
    // the pill block never overlaps an arrow and does not shift as an end arrow
    // appears/disappears. No gutter when not paginating → the ≤5 layout is
    // pixel-identical to before. calculateRows() flows pills into pillsAvailableWidth.
    readonly property real arrowGutter: pageCount > 1 ? Theme.scaled(PillFit.arrowGutter) : 0
    // ringOutset is reserved on both sides as well: a row that packed to exactly
    // effectiveMaxWidth would put its end pills flush against the host's edge,
    // and the outward ring on a selected end pill would be clipped away by hosts
    // that clip to this width (IdlePage's inline preset-row Item does).
    readonly property real pillsAvailableWidth:
        Math.max(0, effectiveMaxWidth - 2 * arrowGutter - 2 * ringOutset)

    implicitHeight: contentColumn.implicitHeight + 2 * ringOutset
    implicitWidth: effectiveMaxWidth
    width: effectiveMaxWidth

    // Keyboard navigation
    activeFocusOnTab: true

    Keys.onLeftPressed: {
        if (focusedIndex > 0) {
            focusedIndex--
            announceCurrentPill()
        } else if (pageCount > 1 && pageIndex > 0) {
            // At the first pill of a later page — page back and land on the last
            // pill of the new page, so keyboard-only users can reach every page.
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
            // At the last pill — page forward and land on the first pill.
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

    // Announce pill when focused
    onActiveFocusChanged: {
        if (activeFocus) announceCurrentPill()
    }

    function announceCurrentPill() {
        if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled && presets.length > 0) {
            // Route through pillLayoutName so keyboard/switch-access announcements match what
            // touch/screen-reader-tap users hear (e.g. pillLabelFn's "Small Pitcher" transform).
            let name = pillLayoutName(focusedIndex)
            let modifiedText = (root.modified && focusedIndex === selectedIndex) ? ", " + TranslationManager.translate("presets.unsaved", "unsaved changes") : ""
            let status = focusedIndex === selectedIndex ? ", " + TranslationManager.translate("presets.selected", "selected") : ""
            let hint = (presets[focusedIndex] && presets[focusedIndex].stateHint)
                ? ", " + presets[focusedIndex].stateHint : ""
            AccessibilityManager.announce(name + modifiedText + status + hint)
        }
    }

    // Base name for layout calculation (no live suffix — avoids layout recalc on every scale tick)
    function pillLayoutName(index) {
        // Hand the PRESET to the callbacks, not the index. They used to look it
        // up again from Settings, and that lookup re-parses the whole stored
        // preset blob — twice per pill, on a path pillSuffixVersion drives from
        // every scale weight change (~10 Hz with a scale connected).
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

    // Display name for pill text — includes live suffix. Reads pillSuffixVersion so bindings
    // update when the parent increments it (e.g. on scale weight change).
    function pillDisplayName(index) {
        var _ = pillSuffixVersion  // Track for reactivity
        var name = pillLayoutName(index)
        if (pillSuffixFn) {
            let suffix = pillSuffixFn(presets[index], index)
            if (suffix) name = name + suffix
        }
        return name
    }

    // Calculate how many pills fit per row
    readonly property real pillSpacing: Theme.scaled(PillFit.spacing)
    readonly property real pillPadding: Theme.scaled(PillFit.pillPadding)  // Horizontal padding inside pill

    // Cached rows model - populated by recalcTimer, not a binding
    property var rowsModel: []

    signal pageChangeRequested(int delta)  // delta is -1 (prev) or +1 (next)
    signal presetSelected(int index)
    signal presetLongPressed(int index)

    // Hidden TextMetrics for measuring pill text widths
    TextMetrics {
        id: textMetrics
        font.pixelSize: Theme.scaled(PillFit.fontSize)
        font.bold: true
    }

    function measureTextWidth(text) {
        textMetrics.text = text
        return textMetrics.width
    }

    // Recalculate when presets, width, modified state, or suffix changes (deferred
    // via timer to avoid destroying Repeater delegates during signal handler chains)
    onPresetsChanged: recalcTimer.restart()
    // pillsAvailableWidth folds in both effectiveMaxWidth and the arrow gutter, so a
    // change in either (incl. pagination turning on/off) re-flows the rows.
    onPillsAvailableWidthChanged: recalcTimer.restart()
    onPillSuffixFnChanged: recalcTimer.restart()
    onPillLabelFnChanged: recalcTimer.restart()
    // Dirty-state changes alter pill widths ("*Name" / " (modified)") so they trigger a
    // layout recalc. Because `modified` is a bindable property, we get changes from any
    // upstream source (ProfileManager, Settings, etc.) via the QML binding system without
    // a direct signal subscription here.
    onModifiedChanged: recalcTimer.restart()
    onModifiedIsReadOnlyChanged: recalcTimer.restart()

    // All model recalculations go through this timer to coalesce rapid changes
    // and ensure delegates aren't destroyed while their signal handlers run
    Timer {
        id: recalcTimer
        interval: 1
        onTriggered: root.rowsModel = root.calculateRows()
    }
    Component.onCompleted: recalcTimer.start()

    // Group presets into rows, distributing evenly BY WIDTH for balanced aesthetics
    function calculateRows() {
        if (presets.length === 0) return []

        // Flow into the pill area (effective width minus any reserved arrow gutters)
        var availableWidth = pillsAvailableWidth
        if (availableWidth <= 0) {
            // Width not yet determined, will recalculate when layout completes
            return []
        }

        // First pass: calculate pill widths based on layout name (no live suffix — avoid recalc on scale ticks)
        // Reserve pillSuffixMaxWidth extra space per pill when a suffix function is provided
        var pillWidths = []
        var totalWidth = 0
        for (let i = 0; i < presets.length; i++) {
            let textWidth = measureTextWidth(pillLayoutName(i)) + (pillSuffixFn ? pillSuffixMaxWidth : 0)
            let pillWidth = PillFit.pillWidth(textWidth, presets[i], Theme.scale)
            pillWidths.push(pillWidth)
            totalWidth += pillWidth
        }
        // Add spacing between pills
        totalWidth += (presets.length - 1) * pillSpacing

        // If everything fits on one row, just return it
        if (totalWidth <= availableWidth) {
            let singleRow = []
            for (let i = 0; i < presets.length; i++) {
                singleRow.push({index: i, preset: presets[i], width: pillWidths[i]})
            }
            return [singleRow]
        }

        // Calculate number of rows needed
        var numRows = Math.ceil(totalWidth / availableWidth)

        // Target width per row (distribute evenly by width, not count)
        var targetRowWidth = totalWidth / numRows

        // Fill rows by width, not count
        var rows = []
        var currentRow = []
        var currentRowWidth = 0

        for (let i = 0; i < presets.length; i++) {
            let pillWidth = pillWidths[i]
            let spacingNeeded = currentRow.length > 0 ? pillSpacing : 0
            let widthIfAdded = currentRowWidth + spacingNeeded + pillWidth

            // Start new row if:
            // 1. Adding this pill would exceed availableWidth AND row is not empty, OR
            // 2. Current row width is already >= target AND there are enough pills left for remaining rows
            let remainingPills = presets.length - i
            let remainingRows = numRows - rows.length
            let shouldStartNewRow = false

            if (currentRow.length > 0 && widthIfAdded > availableWidth) {
                // Would overflow - must start new row
                shouldStartNewRow = true
            } else if (currentRow.length > 0 && currentRowWidth >= targetRowWidth * 0.9 && remainingPills >= remainingRows) {
                // Row is close to target width and we have enough pills for remaining rows
                shouldStartNewRow = true
            }

            if (shouldStartNewRow) {
                rows.push(currentRow)
                currentRow = []
                currentRowWidth = 0
                spacingNeeded = 0

                // Recalculate target for remaining pills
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

    // Announce the resulting page for screen-reader users after a page change.
    // The caller updates pageIndex synchronously inside pageChangeRequested, so by
    // the time this runs both the new position and the windowed `presets` are in
    // effect — announce the position and the pills now shown so the user hears the
    // contents, not just "page 2 of 3".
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

    // Previous-page arrow — only present while paginating, only visible off page 1.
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

    // Next-page arrow — the same asset rotated 180°, only visible off the last page.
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
        // Inset by the ring allowance so an outward ring on the first/last row
        // stays inside the row's own height (the page arrows anchor to this
        // column's verticalCenter, so they follow it).
        y: root.ringOutset
        spacing: Theme.scaled(8)

        Repeater {
            model: root.rowsModel

            Row {
                id: pillRow

                // One row of the calculateRows() layout: an array of pill entries.
                required property var modelData

                anchors.horizontalCenter: parent.horizontalCenter
                spacing: root.pillSpacing

                Repeater {
                    model: pillRow.modelData

                    Rectangle {
                        id: pill

                        // One pill entry: { index, preset }.
                        required property var modelData

                        property bool isSelected: pill.modelData.index === root.selectedIndex
                        property bool isFocused: root.activeFocus && pill.modelData.index === root.focusedIndex
                        // A preset may mark itself as disabled (e.g. a steam "Off" preset
                        // that stops heating instead of setting a temp/time). Render it
                        // muted so it's visibly distinct from real time/temp presets.
                        property bool isDisabled: pill.modelData && pill.modelData.preset && pill.modelData.preset.disabled === true
                        // A preset may mark itself dimmed (e.g. a stale recipe whose
                        // linked bag is finished): rendered faded but fully tappable —
                        // an indication, never a lock (recipe-bag-lifecycle). An
                        // optional `stateHint` string carries the reason to screen
                        // readers (the dimming alone is invisible to them).
                        property bool isDimmed: pill.modelData && pill.modelData.preset && pill.modelData.preset.dimmed === true
                        property string stateHint: (pill.modelData && pill.modelData.preset && pill.modelData.preset.stateHint) || ""

                        width: pillContent.implicitWidth + root.pillPadding
                        height: Theme.scaled(50)
                        radius: Theme.scaled(10)
                        // isDimmed already drops opacity < 1; otherwise, when a
                        // background image is active, nudge to 0.99 so the pill's
                        // translucent insetBackgroundColor scrim actually blends
                        // instead of rendering opaque. See docs/CLAUDE_MD/
                        // QML_GOTCHAS.md "Translucent element renders opaque".
                        opacity: isDimmed
                            ? 0.55
                            : (Theme.glassChrome ? 0.99 : 1.0)

                        color: isSelected
                            ? (isDisabled ? Theme.textSecondaryColor : Theme.primaryColor)
                            : Theme.insetBackgroundColor
                        border.color: isSelected && !isDisabled ? Theme.primaryColor : Theme.textSecondaryColor
                        border.width: 1

                        // Accessibility: Let AccessibleTapHandler handle screen reader interaction
                        // to avoid duplicate focus elements
                        Accessible.ignored: true

                        Behavior on color { ColorAnimation { duration: 150 } }

                        // Selected indicator: a contrasting ring derived from the pill's own
                        // colour — lighter in dark mode, darker in light mode — so the active
                        // preset reads clearly as selected against both the fill and the page
                        // background, matching the active action-button highlight.
                        // Drawn OUTSIDE the pill (negative margins, like the focus ring
                        // below): a Rectangle border paints INWARD, so anchoring it flush
                        // put the ring inside the pill and stole 3px of interior from the
                        // label on every side (#1673).
                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: -root.selectionRingWidth
                            visible: pill.isSelected && !pill.isDisabled
                            color: "transparent"
                            border.width: root.selectionRingWidth
                            border.color: Settings.theme.isDarkMode ? Qt.lighter(pill.color, 1.6) : Qt.darker(pill.color, 1.5)
                            radius: parent.radius + root.selectionRingWidth
                        }

                        // Focus indicator. Sits OUTSIDE the selection ring when the
                        // pill is both selected and focused — it is declared later, so
                        // at equal margins it would paint over all but a sliver of the
                        // selection colour and the two states would be indistinguishable.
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
                                    colorizationColor: pill.isSelected ? Theme.primaryContrastColor : Theme.textColor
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
                                color: pill.isSelected ? Theme.primaryContrastColor : Theme.textColor
                                font.pixelSize: Theme.scaled(PillFit.fontSize)
                                font.bold: true
                                // Decorative - accessibility handled by AccessibleTapHandler
                                Accessible.ignored: true
                            }
                        }

                        // Using TapHandler for better touch responsiveness (avoids Flickable conflicts)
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
                                // Announce selection for accessibility feedback. Route through
                                // pillDisplayName so the tap announcement matches what focus
                                // announces (e.g. pillLabelFn's "Small Pitcher" transform).
                                // pillDisplayName reads the LIVE presets list with this row's
                                // index, which the 1ms rowsModel rebuild can leave stale after
                                // a deletion/reorder — fall back to the row's snapshot name
                                // rather than announcing nothing.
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
