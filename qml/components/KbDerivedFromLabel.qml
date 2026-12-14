import QtQuick
import Decenza

// "Based on X" — the one-line note shown where a profile reached its knowledge
// by SHAPE rather than by name, so the user can tell the relationship was
// inferred from the profile's structure and not read off its title.
//
// An empty `derivedFrom` hides it: the profile resolved by title (its name already
// says where it came from), resolved to nothing, or matched several entries by shape.
//
// Layout sizing belongs to the caller: each surface bounds this differently
// against its own width.
Text {
    id: kbDerivedFromLabel

    // Canonical display name of the KB entry the knowledge came from, or "".
    property string derivedFrom: ""

    visible: kbDerivedFromLabel.text.length > 0
    text: kbDerivedFromLabel.derivedFrom
              ? TranslationManager.translate("profileselector.based_on", "Based on %1")
                    .arg(kbDerivedFromLabel.derivedFrom)
              : ""
    color: Theme.textSecondaryColor
    font: Theme.captionFont
    elide: Text.ElideRight
    Accessible.role: Accessible.StaticText
    Accessible.name: kbDerivedFromLabel.text
    Accessible.ignored: !kbDerivedFromLabel.visible
}
