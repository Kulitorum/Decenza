import QtQuick
import Decenza

// Scanlines over the ENTIRE screen, status bar and dialogs included. The other CRT effects
// are CrtShaderEffect, on the pageStack only.

Item {
    id: crtRoot
    anchors.fill: parent
    visible: Settings.theme.activeShader === "crt"
    enabled: false  // pass input through

    Canvas {
        id: scanlines
        anchors.fill: parent
        renderStrategy: Canvas.Cooperative

        onPaint: {
            var ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            ctx.fillStyle = "rgba(0, 0, 0, 0.08)"
            var gap = 3
            for (let y = 0; y < height; y += gap) {
                ctx.fillRect(0, y, width, 1)
            }
        }

        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
    }
}
