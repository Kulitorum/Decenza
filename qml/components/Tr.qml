import QtQuick
import Decenza

Text {
    id: control

    required property string key
    required property string fallback

    // The translationVersion read is redundant (reading `translate` already establishes
    // the dependency, translationmanager.h); kept deliberately as a historical marker.
    text: {
        var _ = TranslationManager.translationVersion
        return TranslationManager.translate(key, fallback)
    }

    // Subproperties, so instances can override font.bold, font.pixelSize, etc.
    font.family: Theme.bodyFont.family
    font.pixelSize: Theme.bodyFont.pixelSize
    color: Theme.textColor

    // translate() already registers source strings in the native catalog.
}
