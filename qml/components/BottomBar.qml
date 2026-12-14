import QtQuick
import Decenza

// Native adapter for the shared bottom bar. Navigation stays with each page's
// backClicked handler.
SharedBottomBar {
    barStyle: NativeBottomBarStyle {}
    interaction: NativeButtonInteraction {}
    resolvedContentColor: Theme.contentColorOn(barColor, Theme.iconColor)
    backAccessibleName: TranslationManager.translate(
        "bottombar.button.back.accessible",
        "Back. Return to previous screen")
}
