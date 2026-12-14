pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import QtQuick.Layouts
import Decenza

// The D-Flow/A-Flow, flow and pressure editors: the session, header, graph,
// notes, section scrolling and bottom bar. Each page declares its parameter
// sections as this type's children, and lists them in `sections`.
T.Page {
    id: root

    // Set by each editor.
    property string editorTitle
    property alias defaultEditorType: editorSession.defaultEditorType
    property alias titlePrefix: editorSession.titlePrefix
    property alias saveAsDefaultTitle: editorSession.saveAsDefaultTitle
    // { name, item } for each parameter section, in page order.
    property var sections: []
    // Maps a frame index to the name of the section that edits it.
    property var frameSection: function(frameIndex) { return "" }
    property string defaultSection
    property alias sectionSpacing: sectionsColumn.spacing
    property alias doneAccessibleName: bottomBar.doneAccessibleName
    default property alias sectionContent: sectionsColumn.data

    readonly property string pageTitle: profile ? profile.title : editorTitle
    // This page draws its own graph; the last-shot chart would add a second set of curves.
    background: ThemedPageBackground { suppressShotChart: true }

    property alias profile: editorSession.profile
    property alias editorEntryType: editorSession.editorEntryType
    property alias editorEntryTitle: editorSession.editorEntryTitle
    property alias editorEntryFilename: editorSession.editorEntryFilename
    property alias editorEntryIsNew: editorSession.editorEntryIsNew
    readonly property alias session: editorSession
    readonly property alias draft: editorDraft
    property var params: ({})
    readonly property bool profileModified: editorDraft.modified

    property int selectedFrameIndex: -1
    property bool scrollingFromSelection: false

    ProfileEditorDraft { id: editorDraft }

    ProfileEditorSession {
        id: editorSession
        draft: editorDraft
        notesInput: notesField
        onLoaded: {
            root.params = editorDraft.getOrConvertProfileParams()
            root.updateGraph()
        }
    }

    function handleBack(): void { editorSession.handleBack() }

    // Android system back and Escape
    focus: true
    Keys.onReleased: function(event) {
        if (event.key === Qt.Key_Back || event.key === Qt.Key_Escape) {
            event.accepted = true
            handleBack()
        }
    }

    // A value with a fallback, safe for 0 (no JS falsy coercion).
    function val(v, fallback) {
        return (v !== undefined && v !== null) ? v : fallback
    }

    function scrollToSection(sectionName) {
        var section = sections.find(s => s.name === sectionName)
        if (!section) return
        scrollingFromSelection = true
        var flick = editorScrollView.contentItem as Flickable
        flick.contentY = Math.max(0, section.item.y - editorScrollView.height / 4)
        // Clear after the synchronous binding updates have propagated.
        Qt.callLater(function() { root.scrollingFromSelection = false })
    }

    function findCenteredSection() {
        var viewCenter = (editorScrollView.contentItem as Flickable).contentY + editorScrollView.height / 2
        var closest = defaultSection
        var closestDist = 999999
        for (let i = 0; i < sections.length; i++) {
            let s = sections[i]
            if (!s.item.visible || s.item.height === 0) continue
            let dist = Math.abs(viewCenter - (s.item.y + s.item.height / 2))
            if (dist < closestDist) {
                closestDist = dist
                closest = s.name
            }
        }
        return closest
    }

    function sectionToFrame(sectionName) {
        if (!profile || !profile.steps) return -1
        for (let i = 0; i < profile.steps.length; i++) {
            if (frameSection(i) === sectionName) return i
        }
        return -1
    }

    function updateGraph() {
        profileGraph.frames = profile && profile.steps ? profile.steps.slice() : []
    }

    function setParams(newParams) {
        params = newParams
        editorDraft.applyParams(params)
        profile = editorDraft.profile
        updateGraph()
    }

    function updateParam(key, value) {
        var newParams = Object.assign({}, params)
        newParams[key] = value
        setParams(newParams)
    }

    KeyboardAwareContainer {
        id: keyboardContainer
        anchors.fill: parent
        textFields: [notesField.textField]

        Rectangle {
            id: editorModeHeader
            anchors.top: parent.top
            anchors.topMargin: Theme.pageTopMargin
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: Theme.standardMargin
            anchors.rightMargin: Theme.standardMargin
            height: Theme.scaled(50)
            color: Theme.primaryColor
            radius: Theme.cardRadius

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.scaled(15)
                anchors.rightMargin: Theme.scaled(15)

                Text {
                    text: root.editorTitle
                    font.family: Theme.titleFont.family
                    font.pixelSize: Theme.titleFont.pixelSize
                    font.bold: true
                    color: Theme.primaryContrastColor
                    Accessible.role: Accessible.Heading
                    Accessible.name: text
                    Accessible.focusable: true
                }

                Item { Layout.fillWidth: true }
            }
        }

        Item {
            anchors.top: editorModeHeader.bottom
            anchors.topMargin: Theme.scaled(10)
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: bottomBar.top
            anchors.leftMargin: Theme.standardMargin
            anchors.rightMargin: Theme.standardMargin

            RowLayout {
                anchors.fill: parent
                spacing: Theme.scaled(15)

                // Left: the profile graph and description
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: Theme.scaled(8)

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.minimumHeight: Theme.scaled(120)
                        color: Theme.cardBackgroundColor
                        radius: Theme.cardRadius

                        ProfileGraph {
                            id: profileGraph
                            anchors.fill: parent
                            anchors.margins: Theme.scaled(10)
                            frames: []
                            selectedFrameIndex: root.selectedFrameIndex
                            targetWeight: root.profile ? (root.profile.target_weight || 0) : 0
                            targetVolume: root.profile ? (root.profile.target_volume || 0) : 0

                            onFrameSelected: function(index) {
                                root.selectedFrameIndex = index
                                root.scrollToSection(root.frameSection(index))
                            }
                        }
                    }

                    ExpandableTextArea {
                        id: notesField
                        accessibleName: TranslationManager.translate("profileEditor.accessible.profileDescription", "Profile description")
                        text: root.profile ? (root.profile.profile_notes || "") : ""
                        textFont: Theme.labelFont
                        onEditingFinished: {
                            if (root.profile) {
                                root.profile.profile_notes = text
                                root.session.uploadProfile()
                            }
                        }
                    }
                }

                // Right: the parameter sections
                Rectangle {
                    Layout.preferredWidth: Theme.scaled(320)
                    Layout.fillHeight: true
                    color: Theme.cardBackgroundColor
                    radius: Theme.cardRadius

                    ScrollView {
                        id: editorScrollView
                        anchors.fill: parent
                        anchors.margins: Theme.scaled(15)
                        clip: true
                        contentWidth: availableWidth

                        // Selects the frame of the section scrolled to. movingChanged, not
                        // movementEnded, which does not fire for a desktop mouse wheel.
                        Connections {
                            target: editorScrollView.contentItem
                            function onMovingChanged() {
                                if (!(editorScrollView.contentItem as Flickable).moving && !root.scrollingFromSelection) {
                                    let frameIdx = root.sectionToFrame(root.findCenteredSection())
                                    if (frameIdx >= 0 && frameIdx !== root.selectedFrameIndex)
                                        root.selectedFrameIndex = frameIdx
                                }
                            }
                            function onDraggingChanged() {
                                if ((editorScrollView.contentItem as Flickable).dragging)
                                    root.scrollingFromSelection = false
                            }
                        }

                        ColumnLayout {
                            id: sectionsColumn
                            width: editorScrollView.width - Math.max(Theme.scaled(14), editorScrollView.effectiveScrollBarWidth)
                        }
                    }
                }
            }
        }

        ProfileEditorBottomBar {
            id: bottomBar
            session: root.session
            modified: root.profileModified
            keyboardOffset: keyboardContainer.keyboardOffset
        }
    }

    StackView.onActivated: {
        editorSession.loadCurrentProfile()
        Qt.callLater(function() { root.updateGraph() })
    }
}
