pragma Singleton
import QtQuick

// Presentation tokens only; confirmation behavior comes from the production dialog.
SharedButtonStyle {
    property real scale: 1
    property font titleFont: bodyFont
    property font subtitleFont: bodyFont
    property font labelFont: bodyFont
    property string monoFontFamily: Qt.application.font.family
    property int dialogWidth: 440
    property int dialogPadding: 12
    property int cardRadius: 8
    property int buttonRadius: 8
    property color backgroundColor: "#f0f0f0"
    property color dialogDimColor: "#80000000"
    bodyFont: Qt.font({ family: Qt.application.font.family, pixelSize: 16 })
    function capAccessibleText(text: string): string { return text.slice(0, 4000) }
    function contrastColorFor(color: color): color { return "black" }
    readonly property color primaryContentColor: primaryContrastColor
    function contentColorOn(fill: color, fallback: color): color { return fallback }
    function textOnFill(fill: color): color { return contrastColorFor(fill) }
}
