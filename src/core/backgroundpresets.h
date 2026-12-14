#pragma once

#include <QColor>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

// Built-in app backgrounds — the calm alternative to a screensaver photo.
//
// Two independent tables: a COLOUR and, optionally, a PATTERN drawn over it. As separate
// axes every colour can carry every pattern from two short rows of tiles.
//
// Both live in C++ rather than QML so they can be unit-tested headlessly (contrast floors,
// asset existence) and so another surface reads one definition rather than a second copy.
// Same reasoning as widgetCatalogTable() in layoutcatalog.cpp.
//
// A colour supplies the app's flat background; it is never stored as a background image
// (Settings.theme.backgroundImagePath stays empty). Everything readable on it — text,
// secondary text, icons, borders, card fills — is DERIVED from it in Theme.qml, which is
// what lets a pale background work under a dark theme and vice versa.
namespace BackgroundPresets {

struct Colour {
    QString id;
    QString nameKey;       // translation key
    QString nameFallback;  // English
    QString value;         // "#rrggbb"
};

struct Pattern {
    QString id;
    QString nameKey;
    QString nameFallback;
    QString asset;      // qrc path
    double opacity;     // tint strength over the colour
    int tile;           // authored tile edge in px; sets Image.sourceSize when tiling
    double coverage;    // fraction of the tile that is ink — see contrastShift()
};

// Ordered dark to light.
const QVector<Colour>& colours();

// Ordered loosely by how much texture they add. "None" is not an entry; an empty id means
// no pattern.
const QVector<Pattern>& patterns();

// An unknown or empty `id` returns an entry with an empty id, which callers treat as "none",
// so a stale or hand-edited settings value degrades gracefully.
Colour colourById(const QString& id);
Pattern patternById(const QString& id);
bool hasColour(const QString& id);
bool hasPattern(const QString& id);

// The average luminance shift a pattern imposes on the page: opacity weighted by how much
// of the tile is actually ink. A hairline at 18% shifts the pixels it covers a lot and the
// page as a whole very little, so the honest figure for "can text still be read over this"
// is the coverage-weighted one, not the raw opacity.
double contrastShift(const Pattern& pattern);

// --- Deriving a readable foreground from a background colour ------------------

// How far a surface sits from the page, in CIE L*. A card should whisper; an action tile
// has to read as something you press, so they are not the same step.
inline constexpr double kCardLift = 6.0;
inline constexpr double kTileLift = 12.0;
// Secondary text, as a fraction of the way from the text colour back toward the page.
// Close to the ceiling: the tightest colour fails 4.5:1 above ~0.30 once the action tile
// is included, and the mid-tones have less headroom than either end of the ramp.
inline constexpr double kSecondaryMix = 0.28;
// Border, as a fraction of the way from the page toward the text colour.
inline constexpr double kBorderMix = 0.22;

double relativeLuminance(const QColor& c);
double lstar(const QColor& c);
double contrastRatio(const QColor& a, const QColor& b);
QColor mixColours(const QColor& a, const QColor& b, double t);

// Black or white, whichever is genuinely more readable on `fill` — by comparing the two
// real contrast ratios, not by thresholding a brightness value.
QColor contrastColorFor(const QColor& fill);

// A surface `deltaL` away from `base` in perceptual lightness, found by bisection.
// A fixed step in L* rather than a fixed RGB fraction, which is a large perceptual move
// near black and almost nothing at L* 70. Lifts toward white where there is headroom
// above and toward black where there is not, so it never returns `base`.
QColor liftFrom(const QColor& base, double deltaL);

// WCAG AA, body text.
inline constexpr double kMinTextContrast = 4.5;

// `foreground` pushed just far enough away from `background` to clear `minRatio`, keeping
// as much of its own colour as that allows; returned unchanged when it already clears.
//
// For the SEMANTIC palette — warning, error, success, the primary accent — which carries
// meaning in its hue and so is not recomputed from the page like text and borders. It is
// authored against a dark page, and the catalogue offers nine pale ones: #ffaa00 warning
// measures 9.3:1 on Cold Brew and 1.3:1 on Cortado. Nudging each along the axis it is
// already on keeps amber amber and red red.
QColor adjustForContrast(const QColor& foreground, const QColor& background,
                         double minRatio = kMinTextContrast);

// `background` as the DENSEST pattern renders it — shifted toward the ink by the
// coverage-weighted opacity. The semantic palette is sized against this, the worst case,
// rather than the selected pattern, so switching from Dot Grid to Linen does not repaint
// the warning colour. Accent on French Roast measures 4.65:1 bare and 4.19:1 under Linen.
QColor pageUnderDensestPattern(const QColor& background);

struct Derived {
    QColor background;
    QColor text;
    QColor textSecondary;
    QColor surface;      // cards, dialogs, bars
    QColor actionTile;   // pressable tiles, which need the larger step
    QColor border;
};
Derived derive(const QColor& background);

// Table order preserved.
QVariantList coloursAsVariantList();
QVariantList patternsAsVariantList();
QVariantMap colourToVariantMap(const Colour& colour);
// Keys match Derived's fields. Empty map for an invalid colour.
QVariantMap deriveAsVariantMap(const QColor& background);
QVariantMap patternToVariantMap(const Pattern& pattern);

}  // namespace BackgroundPresets
