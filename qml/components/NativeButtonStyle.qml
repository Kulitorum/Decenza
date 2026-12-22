import QtQuick
import Decenza

SharedButtonStyle {
    scaleFactor: Theme.scale
    bodyFont: Theme.bodyFont
    primaryColor: Theme.primaryColor
    primaryContrastColor: Theme.primaryContentColor
    warningButtonColor: Theme.warningButtonColor
    warningForegroundColor: Theme.contrastColorFor(Theme.warningButtonColor)
    errorColor: Theme.errorColor
    destructiveForegroundColor: Theme.textOnFill(Theme.errorColor)
    // A subtle button is a 20% white wash over the card, not a Primary fill.
    subtleForegroundColor: Theme.contentColorOn(Qt.tint(Theme.surfaceColor, Qt.rgba(1, 1, 1, 0.2)),
                                                Theme.primaryContrastColor)
    primaryTextColor: Theme.primaryTextColor
    surfaceColor: Theme.surfaceColor
    cardBackgroundColor: Theme.cardBackgroundColor
    textColor: Theme.textColor
    textSecondaryColor: Theme.textSecondaryColor
    borderColor: Theme.borderColor
    focusMargin: Theme.focusMargin
    focusBorderWidth: Theme.focusBorderWidth
    focusColor: Theme.focusColor
    focusPulseColor: Qt.lighter(Theme.primaryColor, 1.3)
}
