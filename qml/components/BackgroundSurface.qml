pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Window
import Decenza

// The one place a custom app background is drawn — a preset colour, pattern, photo or
// shot chart — for the page, the chooser's tiles and LayoutPreview alike, so a preview
// matches the result by construction. Inputs default to the live settings; the chooser
// overrides them to preview a candidate.
Item {
    id: root

    // "" = no preset.
    property string presetId: Settings.theme.backgroundPreset
    // "" = no pattern. Any pattern over any colour.
    property string patternId: Settings.theme.backgroundPattern
    // Empty when no photo is selected.
    property url imageSource: Settings.theme.backgroundImageUrl
    property bool shotChart: Settings.theme.backgroundSource === "shot"

    // At full strength the chart's thin high-contrast lines make text over it harder to
    // read than over a photo. Applied at draw time, so it is not part of the render cache key.
    readonly property real shotChartWallpaperOpacity: 0.55

    // Resolved catalogue entries ({} when the id is empty or unknown).
    readonly property var _preset: _lookup(Settings.theme.backgroundPresets, presetId)
    readonly property var _pattern: _lookup(Settings.theme.backgroundPatterns, patternId)

    readonly property bool _hasPreset: _preset.id !== undefined
    // `!_hasPreset`: a caller that sets only presetId still inherits the live shotChart,
    // and a surface told to show a specific colour must never show the last shot instead.
    readonly property bool _hasShotChart: shotChart && !_hasPreset
                                          && LastShotChartSource.imageSource.length > 0
    readonly property bool _hasPattern: _pattern.id !== undefined && !_hasShotChart
    readonly property bool _hasImage: !_hasPreset && (_hasShotChart || String(imageSource).length > 0)

    // Read by CurrentPageBackground into Theme.shotChartOnCurrentPage. The drawn state, not
    // the stored one: false while the render is pending, when a preset overrides, and on a
    // page that suppresses the chart, which is when the chrome must stay opaque.
    readonly property bool paintsShotChart: _hasShotChart

    // Per instance, not Theme.textColor: Theme follows the APPLIED preset, which is the
    // wrong colour for a chooser tile previewing a candidate.
    readonly property color surfaceColour: _hasPreset ? _preset.value : Theme.backgroundColor
    readonly property color _patternInk: Theme.contrastColorFor(surfaceColour)

    function _lookup(list, id) {
        if (!id || id.length === 0)
            return ({})
        for (let i = 0; i < list.length; i++) {
            if (list[i].id === id)
                return list[i]
        }
        return ({})
    }

    SharedBackgroundSurface {
        anchors.fill: parent
        baseColor: root.surfaceColour
        patternEnabled: root._hasPattern
        patternSource: root._hasPattern ? root._pattern.asset : ""
        patternInkColor: root._patternInk
        patternTileSize: root._hasPattern ? root._pattern.tile : 0
        patternOpacity: root._hasPattern ? root._pattern.opacity : 0
        photoEnabled: root._hasImage && !root._hasShotChart
        photoSource: root._hasImage && !root._hasShotChart ? root.imageSource : ""
        photoDecodeWidth: Screen.width
        photoDecodeHeight: Screen.height
        onPhotoLoadFailed: function(source) {
            WebDebugLogger.warn("Theme", "BackgroundSurface", ["Background image failed to load:",
                String(source), "- falling back to the theme colour"].join(" "))
        }
    }

    // THE SHOT CHART. Rendered at the surface's own size, so stretched rather than cropped
    // (cropping would drop the shot's last seconds), and given no sourceSize — Qt refuses
    // that on a grabToImage url.
    Image {
        id: shotChartImage
        anchors.fill: parent
        visible: root._hasShotChart && status === Image.Ready
        source: root._hasShotChart ? LastShotChartSource.imageSource : ""
        fillMode: Image.Stretch
        opacity: root.shotChartWallpaperOpacity
        asynchronous: true
        Accessible.ignored: true
        // The url lives as long as the renderer's grab result; a release while bound shows
        // only here.
        onStatusChanged: if (status === Image.Error)
            WebDebugLogger.warn("Theme", "BackgroundSurface", ["Shot-chart image failed to load:", source,
                         "- falling back to the theme colour"].map(String).join(" "))
    }
}
