import QtQuick
import Decenza

// Selectable so the serial can be copied into a support message.
TextEdit {
    required property string serial

    text: serial !== ""
          ? TranslationManager.translate("settings.about.serialNumber", "Serial number: %1").arg(serial)
          : TranslationManager.translate("settings.about.serialUnknown", "Serial number unknown — connect DE1")
    readOnly: true
    selectByMouse: true
    font: Theme.captionFont
    color: Theme.textSecondaryColor
    wrapMode: TextEdit.Wrap
    Accessible.role: Accessible.StaticText
    Accessible.name: text
}
