import QtQuick
import QtQuick.Effects
import Decenza

// The profile's AI knowledge-base entry. Open only through openFor(title), or
// openForShot(title, profileJson) from a surface describing a SHOT: setting
// profileTitle/content by hand and calling open() leaves candidateNames and
// dialInDiff stale.
DecenzaDialog {
    id: knowledgeDialog
    anchors.centerIn: parent
    width: Math.min(Theme.scaled(500), parent.width - Theme.scaled(40))
    height: Math.min(bodyColumn.implicitHeight + Theme.scaled(120), parent.height - Theme.scaled(80))
    padding: 0
    modal: true

    property string profileTitle: ""
    property string content: ""

    // Canonical KB entry names, set only when the frame structure matched
    // several documented profiles; empty for a single match.
    property var candidateNames: []

    // Dial-in differences from the bundled profile the knowledge was authored
    // against. Assigned per open, not bound: producing it loads and walks profiles.
    property var dialInDiff: ({})
    property string _requestId: ""
    property string _requestedJson: ""
    property bool _shotKnowledge: false
    property bool knowledgeLoading: false
    property string knowledgeError: ""

    function openFor(title) {
        _shotKnowledge = false
        profileTitle = title
        requestKnowledge(title, "")
        open()
    }

    // The difference block compares against the profile the shot was PULLED
    // with, so a later catalog edit cannot rewrite an old shot. The prose still
    // comes from the title: a shot's stored profile has no catalog identity.
    function openForShot(title, profileJson) {
        _shotKnowledge = true
        profileTitle = title
        requestKnowledge(title, profileJson || "")
        open()
    }

    function requestKnowledge(title, profileJson) {
        _requestedJson = profileJson
        content = ""
        candidateNames = []
        dialInDiff = ({})
        knowledgeError = ""
        knowledgeLoading = true
        _requestId = ProfileService.requestKnowledge(title, profileJson)
    }

    function dialInDiffForContext(payload) {
        return _shotKnowledge ? (payload.dialInDiffForJson || {}) : (payload.dialInDiff || {})
    }

    Connections {
        target: ProfileService
        function onKnowledgeReady(requestId, title, profileJson, payload, reason) {
            if (requestId !== knowledgeDialog._requestId
                || title !== knowledgeDialog.profileTitle
                || profileJson !== knowledgeDialog._requestedJson)
                return
            knowledgeDialog._requestId = ""
            knowledgeDialog.knowledgeLoading = false
            knowledgeDialog.knowledgeError = reason
            if (reason !== "") return
            knowledgeDialog.candidateNames = payload.candidateNames || []
            knowledgeDialog.content = payload.content || ""
            knowledgeDialog.dialInDiff = knowledgeDialog.dialInDiffForContext(payload)
        }
    }

    onAboutToHide: {
        _requestId = ""
        knowledgeLoading = false
    }

    function formatContent(raw) {
        var lines = raw.split('\n')
        var parts = []
        for (let i = 0; i < lines.length; i++) {
            let line = lines[i]
            if (!line.trim()) continue
            if (line.startsWith('Also matches:') || line.startsWith('AnalysisFlags:')) continue

            let colonIdx = line.indexOf(': ')
            if (colonIdx > 0 && colonIdx <= 35 && !line.startsWith('DO NOT') && !line.startsWith('-')) {
                let label = Theme.escapeHtml(line.substring(0, colonIdx))
                let value = Theme.escapeHtml(line.substring(colonIdx + 2))
                parts.push('<b>' + label + ':</b> ' + value)
            } else if (line.startsWith('DO NOT')) {
                parts.push('<i>' + Theme.escapeHtml(line) + '</i>')
            } else {
                parts.push(Theme.escapeHtml(line))
            }
        }
        return parts.join('<br>')
    }

    header: Item {
        implicitHeight: Theme.scaled(50)

        Row {
            anchors.left: parent.left
            anchors.leftMargin: Theme.scaled(20)
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.scaled(8)

            Image {
                source: "qrc:/icons/sparkle.svg"
                sourceSize.width: Theme.scaled(18)
                sourceSize.height: Theme.scaled(18)
                anchors.verticalCenter: parent.verticalCenter

                layer.enabled: true
                layer.smooth: true
                layer.effect: MultiEffect {
                    colorization: 1.0
                    colorizationColor: Theme.primaryTextColor
                }
            }

            Column {
                spacing: Theme.scaled(2)
                anchors.verticalCenter: parent.verticalCenter

                Text {
                    text: knowledgeDialog.profileTitle
                    font: Theme.titleFont
                    color: Theme.textColor
                }

                // Ambiguous match: name the profiles being shown.
                Text {
                    visible: text.length > 0
                    text: knowledgeDialog.candidateNames.length > 1
                        ? TranslationManager.translate(
                              "profileselector.kb_matches_several",
                              "Same frame structure as %1 — showing all")
                              .arg(knowledgeDialog.candidateNames.join(", "))
                        : ""
                    font: Theme.captionFont
                    color: Theme.textSecondaryColor
                    width: knowledgeDialog.width - Theme.scaled(80)
                    wrapMode: Text.WordWrap
                    Accessible.role: Accessible.StaticText
                    Accessible.name: text
                    Accessible.ignored: !visible
                }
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

    contentItem: Flickable {
        clip: true
        contentHeight: bodyColumn.implicitHeight + Theme.scaled(30)
        flickableDirection: Flickable.VerticalFlick
        boundsBehavior: Flickable.StopAtBounds

        Column {
            id: bodyColumn
            width: parent.width - Theme.scaled(40)
            x: Theme.scaled(20)
            y: Theme.scaled(15)
            spacing: Theme.spacingMedium

            // Above the prose, which describes the ORIGINAL profile.
            ProfileDialInDiffBlock {
                width: parent.width
                diff: knowledgeDialog.dialInDiff
            }

            Text {
                id: knowledgeContent
                width: parent.width
                text: knowledgeDialog.knowledgeLoading
                    ? Theme.escapeHtml(TranslationManager.translate("profileselector.knowledge.loading", "Loading profile knowledge…"))
                    : knowledgeDialog.knowledgeError !== ""
                    ? Theme.escapeHtml(TranslationManager.translate("profileselector.knowledge.failed", "Profile knowledge is unavailable."))
                    : knowledgeDialog.formatContent(knowledgeDialog.content)
                textFormat: Text.StyledText
                color: Theme.textColor
                font: Theme.bodyFont
                wrapMode: Text.WordWrap
                lineHeight: 1.5

                Accessible.role: Accessible.StaticText
                Accessible.name: TranslationManager.translate("profileselector.accessible.knowledgeContent", "Profile knowledge base")
                Accessible.description: Theme.stripMarkdown(knowledgeDialog.content)
                Accessible.focusable: true
                activeFocusOnTab: true
            }
        }
    }

    footer: Item {
        implicitHeight: Theme.scaled(55)

        Rectangle {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            height: 1
            color: Theme.borderColor
        }

        AccessibleButton {
            anchors.centerIn: parent
            width: Theme.scaled(100)
            text: TranslationManager.translate("common.button.ok", "OK")
            accessibleName: TranslationManager.translate("common.accessibility.dismissDialog", "Dismiss dialog")
            onClicked: knowledgeDialog.close()
        }
    }

    background: Rectangle {
        color: Theme.surfaceColor
        radius: Theme.cardRadius
        border.color: Theme.borderColor
    }
}
