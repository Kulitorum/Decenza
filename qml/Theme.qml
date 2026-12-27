pragma Singleton
import QtQuick
import Decenza

QtObject {
    // Reference design size (based on Android tablet in dp)
    readonly property real refWidth: 960
    readonly property real refHeight: 600

    // Set by ThemeViewport (both shells) from the viewport size
    property real scale: 1.0

    property real windowWidth: 960
    property real windowHeight: 600

    // Debug: scale multiplier (1.0 = auto, <1 = smaller, >1 = larger)
    property real scaleMultiplier: 1.0

    // Set by main.qml per current page
    property real pageScaleMultiplier: 1.0

    property bool configurePageScaleEnabled: false
    property string currentPageObjectName: ""
    // Derived from the current route so leaving/returning Home cannot retain a mode
    // published by an earlier page lifecycle callback.
    readonly property string currentOperationMode:
        currentPageObjectName === "idlePage" && PreparationService.state.available
            ? PreparationService.state.mode : ""

    // Page roots have different base types, so pageTitle is a dynamic optional field.
    // qmllint disable missing-property
    readonly property string currentPageTitle: {
        const page = AppShell.currentPage
        return page && page.pageTitle !== undefined ? page.pageTitle : ""
    }
    // qmllint enable missing-property

    // Written by IdlePage's beanCapture engine: net bean weight while an uncaptured dose
    // sits on the scale (-1 when not weighing), and the "dose captured" flash. Read by
    // DoseWeightItem, which can live in the status bar and cannot reach beanCapture.
    // The linter checks the readers, not the writer: `Binding { target: Theme; property:
    // "doseLiveNetG" }` names the property by string, so misnaming it fails only at runtime.
    property real doseLiveNetG: -1
    property bool doseCaptureFlash: false

    // Width of one card in a Beans / Recipes / Equipment card grid `avail` wide:
    // as many ~380 px columns as fit, gaps included.
    function cardGridWidth(avail: real): real {
        const columns = Math.max(1, Math.floor(avail / scaled(380)))
        return (avail - (columns - 1) * spacingMedium) / columns
    }

    // Passes qrc:/icons/... paths through. "" when no asset is bundled.
    function emojiToImage(emoji: var): string {
        if (!emoji) return ""
        if (emoji.indexOf("qrc:") === 0) return emoji
        var cps = []
        for (let i = 0; i < emoji.length; ) {
            let cp = emoji.codePointAt(i)
            i += cp > 0xFFFF ? 2 : 1
            if (cp !== 0xFE0F) cps.push(cp.toString(16))
        }
        return _emojiAssetPath(cps)
    }

    // "" when nothing is bundled (a newer Unicode codepoint, or a sequence the pinned
    // Twemoji upstream does not draw): a path that resolves to nothing renders as a
    // broken-image artefact, so callers drop the emoji instead. EmojiAssets.has() is
    // non-reactive on purpose: the bundled set is fixed at build time.
    property bool _warnedNoEmojiAssets: false
    function _emojiAssetPath(cps: var): string {
        if (!cps || cps.length === 0) return ""
        if (typeof EmojiAssets === "undefined") {
            // NOT dead. The qmldir lists QML files only; C++ types arrive by the module's
            // generated registration, which has failed here before (1,081 ReferenceErrors with
            // a green build; see tests/tst_qmlregistration.cpp). Returning "" keeps the
            // surrounding text; a ReferenceError would blank every binding built through this.
            // Never fix with setContextProperty("EmojiAssets", ...): it shadows the singleton
            // invisibly to qmllint (PR Kulitorum/Decenza#1661). If this fires, look for a
            // runtime qmlRegister* call into "Decenza".
            if (!_warnedNoEmojiAssets) {
                _warnedNoEmojiAssets = true
                WebDebugLogger.warn("Font", "Theme", ["EmojiAssets unresolvable — every emoji in this QML engine "
                           + "will be stripped. The type is registered by "
                           + "the module's generated registration, NOT by the qmldir; a runtime "
                           + "qmlRegister* call into Decenza skips it."].map(String).join(" "))
            }
            return ""
        }
        var key = cps.join("-")
        if (!EmojiAssets.has(key)) return ""
        return EmojiAssets.imageBase + key + ".svg"
    }

    // True for codepoints that would reach a colour-emoji font (sbix PNG decoding on macOS,
    // CBDT/CBLC on Android) and so must render as images.
    function _isEmoji(cp: int): bool {
        // Emoticons
        if (cp >= 0x1F600 && cp <= 0x1F64F) return true
        // Misc Symbols & Pictographs
        if (cp >= 0x1F300 && cp <= 0x1F5FF) return true
        // Transport & Map Symbols
        if (cp >= 0x1F680 && cp <= 0x1F6FF) return true
        // Supplemental Symbols & Pictographs
        if (cp >= 0x1F900 && cp <= 0x1F9FF) return true
        // Symbols & Pictographs Extended-A
        if (cp >= 0x1FA00 && cp <= 0x1FA6F) return true
        // Symbols & Pictographs Extended-B
        if (cp >= 0x1FA70 && cp <= 0x1FAFF) return true
        // Dingbats (✂✈✉✌ etc. — many rendered as color emoji by macOS)
        if (cp >= 0x2702 && cp <= 0x27B0) return true
        // Misc Symbols (☀☁☂☃☄★☎☮☯ etc.)
        if (cp >= 0x2600 && cp <= 0x26FF) return true
        // Outside those blocks but shown as emoji even with no U+FE0F: ⌚⌛ ⏩-⏬ ⏰ ⏳ ◽◾ ➿ ⬛⬜ ⭐ ⭕
        if (cp === 0x231A || cp === 0x231B || (cp >= 0x23E9 && cp <= 0x23EC) || cp === 0x23F0
            || cp === 0x23F3 || cp === 0x25FD || cp === 0x25FE || cp === 0x27BF
            || cp === 0x2B1B || cp === 0x2B1C || cp === 0x2B50 || cp === 0x2B55) return true
        // CJK/enclosed ideographic supplement (🈁🈚🉐 etc.)
        if (cp >= 0x1F200 && cp <= 0x1F2FF) return true
        // Enclosed alphanumeric supplement (Ⓜ🅰🅱 etc.)
        if (cp >= 0x1F100 && cp <= 0x1F1FF) return true
        // Skin tone modifiers (not standalone but may appear)
        if (cp >= 0x1F3FB && cp <= 0x1F3FF) return true
        // Combining enclosing keycap, the tail of "1️⃣" (U+0031 U+FE0F U+20E3); the ASCII base
        // is caught by _isEmojiPresentation.
        if (cp === 0x20E3) return true
        // U+FE0F and ZWJ are handled by the callers
        return false
    }

    // True when `cp` is followed by U+FE0F. "©️" (U+00A9) and "1️⃣" (U+0031) are text
    // codepoints that macOS renders from Apple Color Emoji ONLY because of that selector,
    // which is the render-thread crash path, so the selector is the signal.
    function _isEmojiPresentation(text: string, i: int, cp: int): bool {
        var next = i + (cp > 0xFFFF ? 2 : 1)
        if (next >= text.length || text.codePointAt(next) !== 0xFE0F) return false
        // Deliberately loose: `cp >= 0xA9` includes é, Cyrillic, CJK etc., so a stray U+FE0F
        // after one drops that character (no asset). Enumerating Emoji_Presentation would be
        // exact but large; the cost here is one lost character rather than a crash.
        if (cp >= 0x30 && cp <= 0x39) return true   // keycap digits
        if (cp === 0x23 || cp === 0x2A) return true // keycap # and *
        return cp >= 0xA9
    }

    // Replaces emoji with <img> tags to bundled SVGs, avoiding the CoreText/ImageIO
    // render-thread crash on Apple Color Emoji. Prefer Text.StyledText (RichText disables
    // elide, see QML_GOTCHAS.md). allowMarkup: true ONLY when the caller has already
    // escaped its input and supplies markup; the default escapes untrusted text (Bean Base
    // names, AI replies, release notes) so it cannot inject tags.
    function replaceEmojiWithImg(text: var, pixelSize: var, allowMarkup: var): string {
        if (!text) return ""
        var size = pixelSize || 16
        var result = ""
        var i = 0
        // Text between candidates is copied whole; walking it a code point at a time cost
        // ~6 ms per call on a release note. A candidate is a surrogate (every astral range),
        // U+FE0F or the character before one, or U+2000-2BFF: every BMP character Unicode
        // shows as emoji without U+FE0F lies there, so _isEmoji stays the only list.
        const candidate = /[\u2000-\u2BFF\uD800-\uDFFF\uFE0F]|[^](?=\uFE0F)/g
        while (i < text.length) {
            candidate.lastIndex = i
            const found = candidate.exec(text)
            const stop = found ? found.index : text.length
            if (stop > i) {
                const run = text.substring(i, stop)
                result += allowMarkup ? run : escapeHtml(run)
                i = stop
                continue
            }
            let cp = text.codePointAt(i)
            let charLen = cp > 0xFFFF ? 2 : 1
            if (_isEmoji(cp) || _isEmojiPresentation(text, i, cp)) {
                let emojiCps = [cp]
                let j = i + charLen
                while (j < text.length) {
                    let next = text.codePointAt(j)
                    let nextLen = next > 0xFFFF ? 2 : 1
                    if (next === 0xFE0F) {
                        j += nextLen
                        continue
                    }
                    if (next === 0x200D) {
                        // Consumed only if followed by an emoji
                        let zjPos = j + nextLen
                        if (zjPos < text.length) {
                            let after = text.codePointAt(zjPos)
                            if (_isEmoji(after)) {
                                j = zjPos
                                emojiCps.push(0x200D)
                                emojiCps.push(after)
                                j += after > 0xFFFF ? 2 : 1
                                continue
                            }
                        }
                        break
                    }
                    if (_isEmoji(next) || (next >= 0x1F3FB && next <= 0x1F3FF)) {
                        emojiCps.push(next)
                        j += nextLen
                        continue
                    }
                    break
                }
                let src = _emojiAssetPath(emojiCps.map(function(c) { return c.toString(16) }))
                if (src === "") {
                    i = j
                    continue
                }
                // align="middle" centres it under StyledText (which ignores style=);
                // style="vertical-align" does under RichText.
                result += "<img src=\"" + src + "\" width=\"" + size + "\" height=\"" + size
                    + "\" align=\"middle\" style=\"vertical-align: middle\">"
                i = j
            } else if (cp === 0xFE0F) {
                i += charLen
            } else {
                let chunk = text.substring(i, i + charLen)
                result += allowMarkup ? chunk : escapeHtml(chunk)
                i += charLen
            }
        }
        return result
    }

    // For plain-text Text elements, where <img> tags aren't supported.
    function stripEmoji(text: var): string {
        if (!text) return ""
        var result = ""
        var i = 0
        while (i < text.length) {
            let cp = text.codePointAt(i)
            let charLen = cp > 0xFFFF ? 2 : 1
            if (!_isEmoji(cp) && cp !== 0xFE0F && cp !== 0x200D) {
                result += text.substring(i, i + charLen)
            }
            i += charLen
        }
        return result
    }

    // Plain text for TalkBack/VoiceOver from replaceEmojiWithImg() or MarkdownRenderer output.
    function toAccessibleText(html: var): string {
        if (!html) return ""
        // QTextDocument::toHtml() escapes & < > " and emits &nbsp;, which a screen reader would
        // read aloud. &amp; must be decoded LAST or it re-creates the others.
        return stripEmoji(html.replace(/<[^>]*>/g, ""))
            .replace(/&nbsp;/g, " ")
            .replace(/&lt;/g, "<")
            .replace(/&gt;/g, ">")
            .replace(/&quot;/g, "\"")
            .replace(/&#39;/g, "'")
            .replace(/&amp;/g, "&")
            .trim()
    }

    // Escapes user text for use as CONTENT in StyledText, RichText or MarkdownText. Only &
    // and <: only < opens a tag, and escaping > would break Markdown blockquotes, which AI
    // replies use (verified against Qt 6.11.1). Never use it for an attribute value, which
    // needs quote escaping.
    function escapeHtml(s: var): string {
        return String(s)
            .replace(/&/g, "&amp;")
            .replace(/</g, "&lt;")
    }

    // #rrggbb for <font color> spans. Strips alpha so a translucent custom theme colour
    // does not render the span see-through.
    function colorToHex(c: color): string {
        function h(x) { var s = Math.round(x * 255).toString(16); return s.length < 2 ? "0" + s : s }
        return "#" + h(c.r) + h(c.g) + h(c.b)
    }

    // Hosts must set textFormat: Text.StyledText. Also used directly by the plan
    // components, which bold per-value and so cannot use joinWithBullet.
    readonly property string bulletSep: " <font size=\"+1\"><b>·</b></font> "

    // HTML-escapes each part.
    function joinWithBullet(parts: var): string {
        var sep = bulletSep
        var out = []
        for (let i = 0; i < parts.length; i++) {
            let p = String(parts[i])
            if (p.length > 0) out.push(escapeHtml(p))
        }
        return out.join(sep)
    }

    readonly property int accessibleTextCap: 2000

    // Backs off one code unit rather than split a surrogate pair.
    function _truncateWithEllipsis(s: string, cap: int): string {
        if (s.length <= cap) return s
        var c = s.charCodeAt(cap - 1)
        var cut = (c >= 0xD800 && c <= 0xDBFF) ? cap - 1 : cap
        return s.substring(0, cut) + "\u2026"
    }

    // For Accessible.description on read-only Text.MarkdownText areas, so screen readers
    // don't read formatting characters. Best-effort: nested or malformed spans
    // (***bold-italic***, unclosed **bold) pass through partially.
    function stripMarkdown(text: var): string {
        if (!text) return ""
        var s = String(text)
            .replace(/```[\s\S]*?```/g, " ")
            .replace(/`([^`]+)`/g, "$1")
            .replace(/!\[[^\]]*\]\([^)]*\)/g, "")
            .replace(/\[([^\]]+)\]\([^)]+\)/g, "$1")
            .replace(/\*\*([^*]+)\*\*/g, "$1")
            .replace(/__([^_]+)__/g, "$1")
            .replace(/\*([^*]+)\*/g, "$1")
            .replace(/_([^_]+)_/g, "$1")
            .replace(/~~([^~]+)~~/g, "$1")
            .replace(/^#{1,6}\s+/gm, "")
            .replace(/^\s*[-*+]\s+/gm, "")
            .replace(/^\s*\d+\.\s+/gm, "")
            .replace(/^\s*>\s?/gm, "")
            .replace(/^\s*-{3,}\s*$/gm, "")
            .replace(/\n{3,}/g, "\n\n")
            .trim()
        return _truncateWithEllipsis(s, accessibleTextCap)
    }

    // For plain text in Accessible.description (log output, crash dumps); use
    // stripMarkdown for Markdown.
    function capAccessibleText(text: var): string {
        if (!text) return ""
        return _truncateWithEllipsis(String(text), accessibleTextCap)
    }

    // --- Temperature unit (display/entry only; storage stays Celsius) ---
    // Math is in C++ (TemperatureDisplay). Reading Settings.app.temperatureUnit here in JS
    // is what makes bindings re-evaluate on a unit toggle; reads inside C++ are invisible.
    // The type annotations are safe: an "Unable to assign [undefined] to QString" at
    // DFlowEditorPage.qml:435 (reproduced against 6.11.1) was a stale cross-file qmlcachegen
    // build (docs/CLAUDE_MD/BUILD_PERFORMANCE.md), not this code; unitSuffix returns QString
    // (src/profile/temperaturedisplay.h:71). Six of seven AOT-compile (formatTemperature
    // skips on `.toFixed`; coverage 60.6% -> 60.7%).
    // A time of day as the app shows it: 12-hour or 24-hour, by the system setting.
    function clockTime(date: var): string { return Qt.formatTime(date, Settings.app.use12HourTime ? "h:mmap" : "HH:mm") }
    function tempIsFahrenheit(): bool { return Settings.app.temperatureUnit === "fahrenheit" }
    function tempUnitSuffix(): string { return TemperatureDisplay.unitSuffix(tempIsFahrenheit()) }
    function cToDisplay(celsius: real): real { return TemperatureDisplay.cToDisplay(celsius, tempIsFahrenheit()) }
    function displayToC(value: real): real { return TemperatureDisplay.displayToC(value, tempIsFahrenheit()) }
    // A temperature DELTA/offset scales only (no +32 origin shift): +4°C = +7.2°F.
    function cDeltaToDisplay(deltaCelsius: real): real { return TemperatureDisplay.cDeltaToDisplay(deltaCelsius, tempIsFahrenheit()) }
    function displayToCDelta(deltaValue: real): real { return TemperatureDisplay.displayToCDelta(deltaValue, tempIsFahrenheit()) }
    // `decimals` is optional at some call sites; `: int` coerces an omitted one to 0
    // (qv4jscall_p.h:359-370). The guard covers the annotation ever being removed.
    function formatTemperature(celsius: real, decimals: int): string {
        var d = (decimals === undefined) ? 0 : decimals
        return cToDisplay(celsius).toFixed(d) + tempUnitSuffix()
    }

    function scaled(value: real): int { return Math.round(value * scale) }

    // One set of battery thresholds for every accessory and the host.
    readonly property int batteryLowPercent: 20
    function batteryIcon(level: int, charging: bool): string {
        if (charging) return "qrc:/icons/battery-charging.svg"
        if (level <= 10) return "qrc:/icons/battery-0.svg"
        if (level <= 37) return "qrc:/icons/battery-25.svg"
        if (level <= 62) return "qrc:/icons/battery-50.svg"
        if (level <= 87) return "qrc:/icons/battery-75.svg"
        return "qrc:/icons/battery-100.svg"
    }
    function batteryColor(level: int, charging: bool): color {
        if (charging || level > 50) return successColor
        if (level > batteryLowPercent) return warningColor
        return errorColor
    }

    // Scale without page multiplier (for UI that should stay constant size across pages)
    function scaledBase(value: real): int {
        return Math.round(value * scale / (pageScaleMultiplier || 1.0))
    }

    // Flash-to-identify for the web theme editor. The flash reads inside this function are
    // captured as dependencies of every colour binding that calls it.
    function _c(name: string, value: var): var {
        if (Settings.theme.flashColorName === name && Settings.theme.flashPhase > 0) {
            return Settings.theme.flashPhase % 2 === 1 ? "#ff0000" : "#000000"
        }
        return value
    }

    // Mirror of the canonical Settings.theme.isDarkMode: without it a `Theme.isDarkMode`
    // read is silently undefined, which has caused real bugs.
    readonly property bool isDarkMode: Settings.theme.isDarkMode

    // Translucent "glass" chrome (scrimmed cards, bars, dialogs, inset controls, tiles):
    // forced over an image, otherwise the user's switch. NOT "is a background active" —
    // true with the switch on and no background; use hasBackgroundPreset/hasBackgroundImage.
    readonly property bool glassChrome: hasBackgroundImage
                                        || Settings.theme.glassChrome

    // --- Background colour derivation ----------------------------------------
    //
    // A background colour is known, so what sits on it is derived from it (in C++,
    // BackgroundPresets::derive, so the tests measure what ships). While one is active it
    // REPLACES the palette's background, text, secondary-text, surface, border and icon
    // colours, a custom text colour included: no stored preference suits the whole ramp.
    // Accents, chart series and status colours stay the theme's.
    //
    // The two flags are not interchangeable:
    //   hasBackgroundPreset — legibility, not optional: text, icons, borders and the inset
    //       fill follow the page whatever the user toggled.
    //   glassChrome         — a look the user chose; everything it turns on it must turn off.
    readonly property bool hasBackgroundPreset: Settings.theme.backgroundPreset.length > 0

    // Reads the C++ property DIRECTLY on every evaluation. A cached QML intermediate was a
    // sibling binding on the same NOTIFY, and QML does not order sibling re-evaluation, so a
    // consumer could read the stale empty map (seen live on 2.0.0 build 3494, macOS: every
    // "none" -> preset transition read all nine keys undefined; gone in build 3495).
    // The fallback should never fire; without it an undefined becomes an opaque QColor
    // assignment warning, or a hard Qt.colorEqual() Error at _flatInsetTint.
    function _derivedOr(key: string, fallback: var): var {
        var derived = Settings.theme.derivedBackgroundColors
        if (derived[key] === undefined) {
            WebDebugLogger.warn("Theme", "Theme", ["derivedBackgroundColors." + key + " unexpectedly undefined"
                + " (hasBackgroundPreset=" + hasBackgroundPreset
                + " backgroundPreset=\"" + Settings.theme.backgroundPreset + "\""
                + " derivedKeys=" + Object.keys(derived).length + ") — using fallback"].map(String).join(" "))
            return fallback
        }
        return derived[key]
    }

    // Keep an accent fill only while the derived text can be read on it, e.g. the light
    // palette's #ffffff bar under white text derived from a dark background.
    function _fillCarrying(preferred: color): color {
        return _contrastRatio(textColor, preferred) >= 3.0 ? preferred : _derivedOr("surface", surfaceColor)
    }

    // Resolution order: preset > custom theme colour > built-in default. The preset value
    // arrives already resolved for the current light/dark mode.
    property color backgroundColor: _c("backgroundColor",
        Settings.theme.activeBackgroundPreset.value
            || Settings.theme.customThemeColors.backgroundColor
            || "#1a1a2e")
    // Derived while a preset is active so the status and bottom bars, which fill with it,
    // match the page.
    property color surfaceColor: _c("surfaceColor", hasBackgroundPreset
        ? _derivedOr("surface", Settings.theme.customThemeColors.surfaceColor || "#303048")
        : (Settings.theme.customThemeColors.surfaceColor || "#303048"))

    // The one translucency for every scrim over a background image: a tinted-glass wash, not
    // a dimmer. 0.25 left secondary text illegible over busy photos; 0.4 fixes contrast for
    // all text rather than flattening the text hierarchy.
    readonly property real backgroundScrimAlpha: 0.4

    // The modal dimmer behind a dialog. Material's LIGHT-theme value, verbatim
    // (QQuickMaterialStyle::backgroundDimColor() returns 0x99303030; nothing sets
    // Material.theme here).
    readonly property color dialogDimColor: Qt.rgba(0x30 / 255, 0x30 / 255, 0x30 / 255, 0x99 / 255)

    // Whether the top page actually shows a last-shot chart render (none on a fresh
    // install; ThemedPageBackground.suppressShotChart refuses it on pages with their own
    // graph). Set by CurrentPageBackground; per-page because a page that refuses it paints flat colour.
    // Not read from LastShotChartSource: a file in qml/ cannot see a type in
    // qml/components/, and that compiled clean and threw a ReferenceError at runtime.
    property bool shotChartOnCurrentPage: false

    // A PICTURE is behind the chrome (photo or shot chart), so translucency has something
    // to show; the name predates the chart.
    readonly property bool hasBackgroundImage: Settings.theme.backgroundSource === "image"
                                               || shotChartOnCurrentPage

    // Scrimmed only over an image. Over a flat colour a scrim just undoes the fill's
    // elevation (action tiles lifted 14 L* were scrimmed back to 5.6).
    function chromeFill(base: color): color {
        return hasBackgroundImage ? scrimColor(base) : base
    }

    // Use this, not a hand-rolled Qt.rgba, so every scrim shares backgroundScrimAlpha.
    function scrimColor(baseColor: color): color {
        return Qt.rgba(baseColor.r, baseColor.g, baseColor.b, backgroundScrimAlpha)
    }

    // Black or white by comparing WCAG contrast ratios, not a brightness threshold, which
    // picks white for #ff4444 (3.4:1) when black gives 6.2:1. Alpha is ignored.
    function contrastColorFor(fillColor: color): color {
        var l = _relativeLuminance(fillColor)
        var ratioOnBlack = (l + 0.05) / 0.05
        var ratioOnWhite = 1.05 / (l + 0.05)
        return ratioOnBlack >= ratioOnWhite ? "#000000" : "#FFFFFF"
    }

    // WCAG 2.x relative luminance, not BT.601 brightness.
    function _relativeLuminance(c: color): real {
        function linearise(channel) {
            return channel <= 0.03928 ? channel / 12.92
                                      : Math.pow((channel + 0.055) / 1.055, 2.4)
        }
        return 0.2126 * linearise(c.r) + 0.7152 * linearise(c.g) + 0.0722 * linearise(c.b)
    }

    // Page-level cards. Dialogs use dialogBackgroundColor (same value).
    readonly property color cardBackgroundColor: glassChrome
        ? chromeFill(surfaceColor)
        : surfaceColor

    // Content dialogs/popups. The modal dim behind keeps the glass legible over busy photos.
    readonly property color dialogBackgroundColor: glassChrome
        ? chromeFill(surfaceColor)
        : surfaceColor

    // Recessed fill (text field boxes, switch tracks, active tabs, unselected pills). Over a
    // flat page a scrim of backgroundColor composites to backgroundColor exactly and the
    // control vanishes, so it tints toward the contrast direction instead.
    readonly property color insetBackgroundColor: hasBackgroundPreset || glassChrome
        ? (hasBackgroundImage ? scrimColor(backgroundColor) : _flatInsetTint)
        : backgroundColor

    // Keyed on the preset's derived text when there is one: a preset can be pale under a
    // dark theme, so isDarkMode is the wrong question then. The fallback matches textColor's.
    readonly property color _flatInsetTint: (hasBackgroundPreset ? Qt.colorEqual(_derivedOr("text", Settings.theme.customThemeColors.textColor || "#ffffff"), "#000000") : !isDarkMode)
        ? Qt.rgba(0, 0, 0, 0.06)
        : Qt.rgba(1, 1, 1, 0.10)
    // Dropdown boxes, and headers drawn like them. The text colour, so it shows on any surface.
    readonly property color dropdownColor: Qt.rgba(textColor.r, textColor.g, textColor.b, 0.10)

    // Semantic colours keep their hue but are nudged by the smallest step that clears the
    // contrast floor on the preset page: on Cortado warning measured 1.3:1, error 1.4:1 and
    // success 1.2:1 against 4.5:1 needed; dark pages (5:1 to 9:1) are untouched.
    function _readableOnPage(base: color): color {
        return hasBackgroundPreset
            ? Settings.theme.adjustedForContrast(base, _derivedOr("background", backgroundColor))
            : base
    }
    property color primaryColor: _c("primaryColor", _readableOnPage(Settings.theme.customThemeColors.primaryColor || "#4e85f4"))
    // Idle-screen action tiles: neutral under glass so they match the bars and cards
    // (CustomItem scrims it). Gated on the switch, not the preset, so turning glass off
    // brings the accent back.
    readonly property color actionTileColor: !glassChrome
        ? primaryColor
        : (hasBackgroundPreset ? _derivedOr("actionTile", surfaceColor) : surfaceColor)

    // An opaque tile colour as drawn: scrimmed under glass.
    function tileFill(base: color): color {
        return glassChrome ? chromeFill(base) : base
    }

    // Text/icons on a fill: the palette colour while it is readable, else derived.
    // 3:1 is WCAG's large-text floor; 4.5:1 would flip white-on-primary-blue (3.5:1) to
    // black on every accent button.
    function contentColorOn(fill: color, fallback: color): color {
        return _contrastRatio(fallback, fill) >= 3.0 ? fallback : contrastColorFor(fill)
    }

    // Text/icons on a fill with no content colour of its own (error, warning, success, badges).
    function textOnFill(fill: color): color {
        return contentColorOn(fill, primaryContrastColor)
    }

    // Text/icons on Primary. primaryContrastColor is only the user's setting: a palette can
    // pair it with a Primary it does not read on.
    readonly property color primaryContentColor: textOnFill(primaryColor)

    // Primary used AS text, an icon or a link. A palette whose Primary is a pale tile fill
    // (the default light theme) uses Primary Contrast instead.
    readonly property color primaryTextColor:
        _contrastRatio(primaryColor, surfaceColor) >= 3.0 ? primaryColor
        : contentColorOn(surfaceColor, primaryContrastColor)

    function _contrastRatio(a: color, b: color): real {
        var la = _relativeLuminance(a)
        var lb = _relativeLuminance(b)
        return (Math.max(la, lb) + 0.05) / (Math.min(la, lb) + 0.05)
    }

    // For idle-screen buttons that draw their OWN ActionButton/Rectangle (Sleep, Quit,
    // History, ...) rather than a CustomItem tile: the same neutral glass as the tiles.
    function actionButtonFill(baseColor: color): color {
        return glassChrome ? cardBackgroundColor : baseColor
    }

    // For the background chooser's preview, whose candidate fill is not Theme's until
    // Apply; the glass branch above ignores baseColor. A transparent override defers.
    function actionButtonFillOn(baseColor: color, overrideFill: color): color {
        return (glassChrome && overrideFill.a > 0) ? overrideFill : actionButtonFill(baseColor)
    }
    property color secondaryColor: _c("secondaryColor", Settings.theme.customThemeColors.secondaryColor || "#c0c5e3")
    property color textColor: _c("textColor", hasBackgroundPreset
        ? _derivedOr("text", Settings.theme.customThemeColors.textColor || "#ffffff")
        : (Settings.theme.customThemeColors.textColor || "#ffffff"))
    // Under glass, pushed AWAY from the page everywhere, cards included (scrimmed cards over
    // a busy photo were as hard to read as bare text): lighter in dark mode, darker in light.
    function _textSecondaryFallback(): color {
        return glassChrome
            ? (isDarkMode ? Qt.lighter(Settings.theme.customThemeColors.textSecondaryColor || "#a0a8b8", 1.4)
                          : Qt.darker(Settings.theme.customThemeColors.textSecondaryColor || "#a0a8b8", 1.4))
            : (Settings.theme.customThemeColors.textSecondaryColor || "#a0a8b8")
    }
    property color textSecondaryColor: _c("textSecondaryColor", hasBackgroundPreset
        ? _derivedOr("textSecondary", _textSecondaryFallback())
        : _textSecondaryFallback())

    readonly property color textSecondaryOnBackgroundColor: textSecondaryColor
    // All five run through _readableOnPage — see the note above primaryColor.
    property color accentColor: _c("accentColor", _readableOnPage(Settings.theme.customThemeColors.accentColor || "#e94560"))
    property color successColor: _c("successColor", _readableOnPage(Settings.theme.customThemeColors.successColor || "#00cc6d"))
    property color warningColor: _c("warningColor", _readableOnPage(Settings.theme.customThemeColors.warningColor || "#ffaa00"))
    property color highlightColor: _c("highlightColor", _readableOnPage(Settings.theme.customThemeColors.highlightColor || "#ffaa00"))
    property color errorColor: _c("errorColor", _readableOnPage(Settings.theme.customThemeColors.errorColor || "#ff4444"))
    property color borderColor: _c("borderColor", hasBackgroundPreset
        ? _derivedOr("border", Settings.theme.customThemeColors.borderColor || "#3a3a4e")
        : (Settings.theme.customThemeColors.borderColor || "#3a3a4e"))
    property color primaryContrastColor: _c("primaryContrastColor", Settings.theme.customThemeColors.primaryContrastColor || "#ffffff")
    property color iconColor: _c("iconColor", hasBackgroundPreset
        ? _derivedOr("text", Settings.theme.customThemeColors.iconColor || "#ffffff")
        : (Settings.theme.customThemeColors.iconColor || "#ffffff"))
    property color bottomBarColor: _c("bottomBarColor", hasBackgroundPreset
        ? _fillCarrying(Settings.theme.customThemeColors.bottomBarColor || "#4e85f4")
        : (Settings.theme.customThemeColors.bottomBarColor || "#4e85f4"))

    // --- Layout zone style presets (composable-brew-bar) -----------------
    // A zone's "style" option: "standard" (default), "surface", or "accentBar" (the
    // PR Kulitorum/Decenza#1364 look).
    function zoneBackgroundColor(style: string): color {
        if (style === "accentBar") return primaryColor
        if (style === "surface")   return surfaceColor
        return "transparent"
    }
    function zoneTextColor(style: string): color {
        if (style === "accentBar") return primaryContentColor
        return textColor
    }
    function zoneValueBold(style: string): bool {
        return style === "accentBar"
    }
    // Grind/Ratio/Temp pills, contrasting with the zone's own background.
    function zoneChipColor(style: string): color {
        if (style === "accentBar") return primaryContentColor
        if (style === "surface")   return insetBackgroundColor
        return surfaceColor
    }
    // Pill value text. The accentBar chip is filled with the zone's own text colour, so it
    // needs another one. zoneText may be LayoutPreview's candidate, which the chip fill
    // follows only under glass.
    function zoneChipTextColor(style: string, zoneText: color): color {
        if (glassChrome) return zoneText
        return style === "accentBar" ? primaryColor : textColor
    }

    // The highlight nudged until it reads on an opaque chip; glass keeps it as set.
    function zoneChipHighlightColor(style: string): color {
        var chip = zoneChipColor(style)
        return glassChrome || chip.a < 1 ? highlightColor
                                         : Settings.theme.adjustedForContrast(highlightColor, chip)
    }

    // Chart line colors
    property color pressureColor: _c("pressureColor", Settings.theme.customThemeColors.pressureColor || "#18c37e")
    property color pressureGoalColor: _c("pressureGoalColor", Settings.theme.customThemeColors.pressureGoalColor || "#69fdb3")
    property color flowColor: _c("flowColor", Settings.theme.customThemeColors.flowColor || "#4e85f4")
    property color flowGoalColor: _c("flowGoalColor", Settings.theme.customThemeColors.flowGoalColor || "#7aaaff")
    property color portalEcColor: _c("portalEcColor", Settings.theme.customThemeColors.portalEcColor || (isDarkMode ? "#26d7bb" : "#007d68"))
    property color portalTemperatureColor: _c("portalTemperatureColor", Settings.theme.customThemeColors.portalTemperatureColor || (isDarkMode ? "#dd83ff" : "#872cac"))
    property color temperatureColor: _c("temperatureColor", Settings.theme.customThemeColors.temperatureColor || "#e73249")
    property color temperatureGoalColor: _c("temperatureGoalColor", Settings.theme.customThemeColors.temperatureGoalColor || "#ffa5a6")
    property color weightColor: _c("weightColor", Settings.theme.customThemeColors.weightColor || "#a2693d")
    property color weightFlowColor: _c("weightFlowColor", Settings.theme.customThemeColors.weightFlowColor || "#d4a574")
    property color resistanceColor: _c("resistanceColor", Settings.theme.customThemeColors.resistanceColor || "#eae83d")
    property color conductanceColor: _c("conductanceColor", Settings.theme.customThemeColors.conductanceColor || "#00d2d3")
    property color conductanceDerivativeColor: _c("conductanceDerivativeColor", Settings.theme.customThemeColors.conductanceDerivativeColor || "#e056a0")
    property color darcyResistanceColor: _c("darcyResistanceColor", Settings.theme.customThemeColors.darcyResistanceColor || "#f0a500")
    property color temperatureMixColor: _c("temperatureMixColor", Settings.theme.customThemeColors.temperatureMixColor || "#ce93d8")
    // Deeper, not paler like the other goals: both temperature goals sit within ~1°C, and
    // a pale mix goal reads as temperatureGoalColor. Visualizer does the same (#EE3377 vs
    // #AA3477).
    property color temperatureMixGoalColor: _c("temperatureMixGoalColor", Settings.theme.customThemeColors.temperatureMixGoalColor || "#a678b8")
    property color waterLevelColor: _c("waterLevelColor", Settings.theme.customThemeColors.waterLevelColor || "#4e85f4")

    // Tracking status colors (profile goal vs actual)
    property color trackOnTargetColor: _c("trackOnTargetColor", Settings.theme.customThemeColors.trackOnTargetColor || "#00cc6d")
    property color trackDriftingColor: _c("trackDriftingColor", Settings.theme.customThemeColors.trackDriftingColor || "#f0ad4e")
    property color trackOffTargetColor: _c("trackOffTargetColor", Settings.theme.customThemeColors.trackOffTargetColor || "#e94560")

    // Floors keep low goals (e.g. 0.5 mL/s flow) from going red on tiny deltas.
    function trackingColor(delta: real, goal: real, isPressure: var): color {
        var floorGood = isPressure ? 0.8 : 0.4
        var floorWarn = isPressure ? 1.8 : 0.8
        var threshGood = Math.max(floorGood, goal * 0.25)
        var threshWarn = Math.max(floorWarn, goal * 0.50)
        if (delta < threshGood) return trackOnTargetColor
        if (delta < threshWarn) return trackDriftingColor
        return trackOffTargetColor
    }

    // Pastel overlay text, lightened toward white for dark backgrounds.
    function tintedOverlayColor(baseColor: color, alpha: real): color {
        return Qt.rgba(0.7 + baseColor.r * 0.3, 0.7 + baseColor.g * 0.3, 0.7 + baseColor.b * 0.3, alpha)
    }

    // DYE measurement colors (Shot Info page)
    property color dyeDoseColor: _c("dyeDoseColor", Settings.theme.customThemeColors.dyeDoseColor || "#6F4E37")
    property color dyeOutputColor: _c("dyeOutputColor", Settings.theme.customThemeColors.dyeOutputColor || "#9C27B0")
    property color dyeTdsColor: _c("dyeTdsColor", Settings.theme.customThemeColors.dyeTdsColor || "#FF9800")
    property color dyeEyColor: _c("dyeEyColor", Settings.theme.customThemeColors.dyeEyColor || "#a2693d")

    // Empty when registration failed (Qt.font() then uses the application default). Set on
    // every role so a Quick Controls style default cannot displace it (#1537).
    readonly property string fontFamily: Settings.theme.bundledFontFamily

    // Decenza Sans (Latin, Greek, Cyrillic), then Noto Sans Math for symbols (→ ▶ ⧉).
    // Qt also checks complex-script shaping when choosing a face (Qt 6.12
    // qfontdatabase.cpp:781-786,807-813), so other scripts still need platform fallbacks.
    // Empty entries are dropped: Qt resolves "" to the application default.
    readonly property var fontFamilies: {
        var f = []
        if (fontFamily) f.push(fontFamily)
        if (Settings.theme.symbolFontFamily) f.push(Settings.theme.symbolFontFamily)
        return f
    }

    // Defaults live once in SettingsTheme; never re-hardcode one here.
    readonly property font headingFont: Qt.font({ families: fontFamilies, pixelSize: scaled(Settings.theme.effectiveFontSizes.headingSize), bold: true })
    readonly property font titleFont: Qt.font({ families: fontFamilies, pixelSize: scaled(Settings.theme.effectiveFontSizes.titleSize), bold: true })
    readonly property font subtitleFont: Qt.font({ families: fontFamilies, pixelSize: scaled(Settings.theme.effectiveFontSizes.subtitleSize), bold: true })
    readonly property font bodyFont: Qt.font({ families: fontFamilies, pixelSize: scaled(Settings.theme.effectiveFontSizes.bodySize) })
    readonly property font labelFont: Qt.font({ families: fontFamilies, pixelSize: scaled(Settings.theme.effectiveFontSizes.labelSize) })
    readonly property font captionFont: Qt.font({ families: fontFamilies, pixelSize: scaled(Settings.theme.effectiveFontSizes.captionSize) })
    readonly property font smallFont: Qt.font({ families: fontFamilies, pixelSize: scaled(Settings.theme.effectiveFontSizes.smallSize) })
    readonly property font valueFont: Qt.font({ families: fontFamilies, pixelSize: scaled(Settings.theme.effectiveFontSizes.valueSize), bold: true })
    readonly property font timerFont: Qt.font({ families: fontFamilies, pixelSize: scaled(Settings.theme.effectiveFontSizes.timerSize), bold: true })

    // "monospace" is not a family on macOS/iOS/Windows: it triggers a slow font-alias scan
    // and a startup warning. Use this, never the literal.
    readonly property string monoFontFamily: {
        switch (Qt.platform.os) {
            case "osx":
            case "ios": return "Menlo"
            case "windows": return "Consolas"
            default: return "monospace"  // android / linux: the generic resolves
        }
    }

    // Scaled dimensions
    readonly property int buttonRadius: scaled(12)
    readonly property int cardRadius: scaled(16)
    readonly property int standardMargin: scaled(16)
    readonly property int graphLineWidth: Math.max(1, scaled(1))

    // Layout constants
    readonly property int statusBarHeight: scaled(70)
    readonly property int bottomBarHeight: scaled(70)
    readonly property int pageTopMargin: scaled(80)

    // 44dp minimum per Apple/Google guidelines
    readonly property int touchTargetMin: scaled(44)
    // The bordered chips in the post-shot review header (quality badges, header pills).
    readonly property int chipHeight: scaled(28)
    readonly property int touchTargetMedium: scaled(48)
    readonly property int touchTargetLarge: scaled(56)

    // Spacing
    readonly property int spacingSmall: scaled(8)
    readonly property int spacingMedium: scaled(16)
    readonly property int spacingLarge: scaled(24)

    readonly property int dialogWidth: Math.max(scaled(280), windowWidth * 0.4)
    readonly property int dialogPadding: scaled(24)

    // Charts
    readonly property int chartMarginSmall: scaled(10)
    readonly property int chartMarginLarge: scaled(40)

    // Shadows
    readonly property color shadowColor: "#40000000"
    // Dark strip behind a caption drawn over an image (theme-library thumbnails)
    readonly property color imageCaptionBackgroundColor: "#99000000"

    // Button states
    readonly property color buttonPressed: Qt.darker(primaryColor, 1.1)
    property color buttonDisabled: _c("buttonDisabled", Settings.theme.customThemeColors.buttonDisabled || "#555555")

    // UI indicator colors
    property color stopMarkerColor: _c("stopMarkerColor", Settings.theme.customThemeColors.stopMarkerColor || "#FF6B6B")
    property color frameMarkerColor: _c("frameMarkerColor", Settings.theme.customThemeColors.frameMarkerColor || "#66ffffff")
    // Text on the page, so _readableOnPage applies. Not to the markers above: they sit on
    // a chart, and frameMarkerColor's alpha would be flattened.
    property color modifiedIndicatorColor: _c("modifiedIndicatorColor", _readableOnPage(Settings.theme.customThemeColors.modifiedIndicatorColor || "#FFCC00"))
    property color simulationIndicatorColor: _c("simulationIndicatorColor", _readableOnPage(Settings.theme.customThemeColors.simulationIndicatorColor || "#E65100"))
    property color warningButtonColor: _c("warningButtonColor", Settings.theme.customThemeColors.warningButtonColor || "#FFA500")

    // List/table colors
    property color rowAlternateColor: _c("rowAlternateColor", Settings.theme.customThemeColors.rowAlternateColor || "#1a1a1a")
    property color rowAlternateLightColor: _c("rowAlternateLightColor", Settings.theme.customThemeColors.rowAlternateLightColor || "#222222")

    // Source badge colors (profile/shot import pages)
    property color sourceBadgeBlueColor: _c("sourceBadgeBlueColor", Settings.theme.customThemeColors.sourceBadgeBlueColor || "#4a90d9")
    property color sourceBadgeGreenColor: _c("sourceBadgeGreenColor", Settings.theme.customThemeColors.sourceBadgeGreenColor || "#4ad94a")
    property color sourceBadgeOrangeColor: _c("sourceBadgeOrangeColor", Settings.theme.customThemeColors.sourceBadgeOrangeColor || "#d9a04a")

    // Focus indicator styles
    readonly property color focusColor: primaryColor
    readonly property int focusBorderWidth: 3
    readonly property int focusMargin: 2
}
