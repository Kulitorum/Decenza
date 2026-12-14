#include "settings_theme.h"
#include "themeeditoroptions.h"

#include <algorithm>
#include "backgroundpresets.h"
#include "core/fontlogging.h"
#include "core/themelogging.h"
#include "screensaver/backgroundimagecatalog.h"
#include "settings.h"

#include <QUrl>
#include <QtMath>
#include <QColor>
#include <QGuiApplication>
#include <QStyleHints>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>

// Named once so a typo fails to compile rather than silently never matching.
namespace {
constexpr const char* kBackgroundSourceNone = "none";
constexpr const char* kBackgroundSourceColour = "colour";
constexpr const char* kBackgroundSourceImage = "image";
constexpr const char* kBackgroundSourceShot = "shot";
}  // namespace

#ifdef Q_OS_IOS
#include "screensaver/iosbrightness.h"
#endif

#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif

SettingsTheme::SettingsTheme(QObject* parent)
    : QObject(parent)
{
}

bool SettingsTheme::glassChrome() const {
    return m_settings.value("theme/glassChrome", false).toBool();
}

void SettingsTheme::setGlassChrome(bool enabled) {
    if (glassChrome() != enabled) {
        m_settings.setValue("theme/glassChrome", enabled);
        emit glassChromeChanged();
    }
}

QUrl SettingsTheme::backgroundImageUrl() const {
    return localImageUrl(backgroundImagePath());
}

QUrl SettingsTheme::localImageUrl(const QString& path) const {
    return path.isEmpty() ? QUrl() : QUrl::fromLocalFile(path);
}

QString SettingsTheme::backgroundImagePath() const {
    return m_settings.value("theme/backgroundImagePath", "").toString();
}

QJsonObject SettingsTheme::savedAppearance() const
{
    const QString source = backgroundSource();
    QString image = m_settings.value("theme/backgroundImageReference").toString();
    if (source == QLatin1String("image") && m_backgroundImageCatalogOwner) {
        const QString current = m_backgroundImageCatalog->providedImageReference(backgroundImagePath());
        if (!current.isEmpty()) image = current;
    }
    const QString savedSource = !image.isEmpty() ? QStringLiteral("image")
        : source == QLatin1String("image") ? QStringLiteral("none") : source;
    return {{QStringLiteral("glassChrome"), glassChrome()},
            {QStringLiteral("background"), QJsonObject{
                {QStringLiteral("source"), savedSource},
                {QStringLiteral("image"), image},
                {QStringLiteral("preset"), backgroundPreset()},
                {QStringLiteral("pattern"), backgroundPattern()},
                {QStringLiteral("shotAdvanced"), backgroundShotAdvanced()}}}};
}

void SettingsTheme::applySavedAppearance(const QJsonObject& appearance)
{
    if (appearance.value(QStringLiteral("glassChrome")).isBool())
        setGlassChrome(appearance.value(QStringLiteral("glassChrome")).toBool());
    const QJsonObject background = appearance.value(QStringLiteral("background")).toObject();
    const QString source = background.value(QStringLiteral("source")).toString();
    if (source == QLatin1String("none")) clearBackground();
    else if (source == QLatin1String("colour")) setBackgroundPreset(background.value(QStringLiteral("preset")).toString());
    else if (source == QLatin1String("shot")) selectShotChartBackground(background.value(QStringLiteral("shotAdvanced")).toBool());
    else if (source == QLatin1String("image")) {
        clearBackground();
        m_settings.setValue("theme/backgroundImageReference", background.value(QStringLiteral("image")).toString());
        restoreProvidedBackgroundImage();
    }
    if (background.value(QStringLiteral("pattern")).isString())
        setBackgroundPattern(background.value(QStringLiteral("pattern")).toString());
}

void SettingsTheme::setBackgroundImageCatalog(BackgroundImageCatalog* catalog)
{
    if (m_backgroundImageCatalog == catalog && m_backgroundImageCatalogOwner) return;
    m_backgroundImageCatalog = catalog;
    m_backgroundImageCatalogOwner = catalog ? catalog->ownerObject() : nullptr;
    if (catalog)
        catalog->watchBackgroundImageChanges(this, [this] { restoreProvidedBackgroundImage(); });
    restoreProvidedBackgroundImage();
}

void SettingsTheme::restoreProvidedBackgroundImage()
{
    const QString reference = m_settings.value("theme/backgroundImageReference").toString();
    if (!m_backgroundImageCatalogOwner || reference.isEmpty()) return;
    const QString path = m_backgroundImageCatalog->resolveProvidedImageReference(reference);
    if (!path.isEmpty() && (path != backgroundImagePath() || backgroundSource() != QLatin1String("image"))) {
        setBackgroundImagePath(path);
        m_settings.setValue("theme/backgroundImageReference", reference);
    }
}

void SettingsTheme::setBackgroundImagePath(const QString& path) {
    m_settings.remove("theme/backgroundImageReference");
    const QString before = backgroundSource();
    if (backgroundImagePath() != path) {
        m_settings.setValue("theme/backgroundImagePath", path);
        emit backgroundImagePathChanged();
    }
    // Outside the != guard: re-selecting the image already set must still clear a
    // colour, or the two could both be live.
    if (!path.isEmpty()) {
        storeBackgroundSource(kBackgroundSourceImage);
        clearBackgroundPreset("a background image was chosen instead");
    } else if (storedBackgroundSource() == kBackgroundSourceImage) {
        // Safe only because every caller switching source stores the new kind BEFORE
        // clearing the old parameter, so a nested clear finds a key that no longer names
        // it. Reverse that and this releases a source just selected —
        // clearingOneSourceDoesNotDisturbAnother catches it.
        storeBackgroundSource(QString::fromLatin1(kBackgroundSourceNone));
    }
    notifyBackgroundSourceChanged(before);
}

QString SettingsTheme::backgroundPreset() const {
    const QString id = m_settings.value("theme/backgroundPreset", "").toString();
    // A downgrade, a hand-edited ini, or a colour removed in a later release.
    if (!id.isEmpty() && !BackgroundPresets::hasColour(id)) {
        if (!m_warnedUnknownIds.contains(id)) {
            m_warnedUnknownIds.insert(id);
            THEME_WARN_STDERR("Background",
                QStringLiteral("Stored background colour %1 is not in this build's "
                               "catalogue - showing no background colour. Pick one again "
                               "in Settings > Machine > Theme Mode.").arg(id));
        }
        return QString();
    }
    return id;
}

void SettingsTheme::setBackgroundPreset(const QString& id) {
    m_settings.remove("theme/backgroundImageReference");
    const QString before = backgroundSource();
    // An unknown id is a caller bug, not a request to clear: a backup naming a colour
    // this build does not know must not wipe the device's colour.
    if (!id.isEmpty() && !BackgroundPresets::hasColour(id)) {
        THEME_WARN_STDERR("Background",
            QStringLiteral("Ignoring unknown background colour id: %1 - keeping %2")
                .arg(id, backgroundPreset().isEmpty() ? QStringLiteral("none")
                                                      : backgroundPreset()));
        return;
    }
    if (backgroundPreset() != id) {
        if (!id.isEmpty() || !backgroundPreset().isEmpty()) {
            THEME_INFO_STDERR("Background", QStringLiteral("Background colour: %1")
                .arg(id.isEmpty() ? QStringLiteral("none") : id));
        }
        m_settings.setValue("theme/backgroundPreset", id);
        emit backgroundPresetChanged();
    }
    if (!id.isEmpty()) {
        storeBackgroundSource(kBackgroundSourceColour);
        setBackgroundImagePath(QString());
    } else if (storedBackgroundSource() == kBackgroundSourceColour) {
        // Otherwise source "colour" with no preset logs "not backed by a value" on every
        // launch (152 times in one dev machine's log). Same ordering dependency as in
        // setBackgroundImagePath.
        storeBackgroundSource(QString::fromLatin1(kBackgroundSourceNone));
    }
    notifyBackgroundSourceChanged(before);
}

// --- Which KIND of background is active -------------------------------------------
//
// A stored source is believed only when its PARAMETER backs it up; otherwise it is
// derived from the values set, which is also what an install predating the key needs.
// Nothing is rewritten on read.
QString SettingsTheme::storedBackgroundSource() const {
    return m_settings.value("theme/backgroundSource", "").toString();
}

QString SettingsTheme::backgroundSource() const {
    const QString stored = storedBackgroundSource();
    if (stored == kBackgroundSourceShot)
        return stored;
    if (stored == kBackgroundSourceColour && !backgroundPreset().isEmpty())
        return stored;
    if (stored == kBackgroundSourceImage && !backgroundImagePath().isEmpty())
        return stored;
    if (stored == kBackgroundSourceNone && backgroundPreset().isEmpty()
        && backgroundImagePath().isEmpty())
        return stored;

    const QString derived = !backgroundPreset().isEmpty()
        ? QString::fromLatin1(kBackgroundSourceColour)
        : (!backgroundImagePath().isEmpty() ? QString::fromLatin1(kBackgroundSourceImage)
                                            : QString::fromLatin1(kBackgroundSourceNone));
    // Silently overriding a stored value makes "my background keeps resetting"
    // undiagnosable. Once per value.
    if (!stored.isEmpty() && stored != derived) {
        const QString note = stored + QStringLiteral("->") + derived;
        if (!m_warnedUnknownIds.contains(note)) {
            m_warnedUnknownIds.insert(note);
            THEME_INFO_STDERR("Background",
                QStringLiteral("Stored background source %1 is not backed by a value this "
                               "build can draw - using %2").arg(stored, derived));
        }
    }
    return derived;
}

bool SettingsTheme::backgroundShotAdvanced() const {
    return m_settings.value("theme/backgroundShotAdvanced", false).toBool();
}

void SettingsTheme::storeBackgroundSource(const QString& source) {
    if (source != kBackgroundSourceNone && source != kBackgroundSourceColour
        && source != kBackgroundSourceImage && source != kBackgroundSourceShot) {
        THEME_WARN_STDERR("Background",
            QStringLiteral("Ignoring unknown background source: %1 - keeping %2")
                .arg(source, backgroundSource()));
        return;
    }
    m_settings.setValue("theme/backgroundSource", source);
}

// The DERIVED value, not the stored key: clearing an image path leaves the key saying
// "image" while the getter derives "none", so guarding on the key would leave ~70 chrome
// call sites (Theme.hasBackgroundImage, Theme.glassChrome) translucent over no photo.
void SettingsTheme::notifyBackgroundSourceChanged(const QString& before) {
    if (backgroundSource() != before)
        emit backgroundSourceChanged();
}

void SettingsTheme::selectShotChartBackground(bool advanced) {
    m_settings.remove("theme/backgroundImageReference");
    const QString before = backgroundSource();
    const bool advancedChanged = backgroundShotAdvanced() != advanced;
    if (advancedChanged)
        m_settings.setValue("theme/backgroundShotAdvanced", advanced);

    THEME_INFO_STDERR("Background", QStringLiteral("Background: last shot chart %1")
        .arg(advanced ? QStringLiteral("(advanced)") : QStringLiteral("(basic)")));
    storeBackgroundSource(QString::fromLatin1(kBackgroundSourceShot));
    clearBackgroundPreset("the last-shot chart was chosen instead");
    setBackgroundImagePath(QString());

    // The advanced flag NOTIFYs on backgroundSourceChanged, and flipping it while already
    // on the chart moves no source, so without this the renderer would never re-grab.
    if (advancedChanged && backgroundSource() == before)
        emit backgroundSourceChanged();
    else
        notifyBackgroundSourceChanged(before);
}

void SettingsTheme::clearBackground() {
    m_settings.remove("theme/backgroundImageReference");
    const QString before = backgroundSource();
    // Parameters first, source last: the other order emits while the old image path is
    // still set, and a binding reading backgroundSource latches the value being cleared.
    clearBackgroundPreset("the background was cleared");
    setBackgroundImagePath(QString());
    storeBackgroundSource(QString::fromLatin1(kBackgroundSourceNone));
    notifyBackgroundSourceChanged(before);
}

void SettingsTheme::clearBackgroundPreset(const char* reason) {
    if (backgroundPreset().isEmpty())
        return;
    THEME_INFO_STDERR("Background", QStringLiteral("Clearing background colour %1 - %2")
        .arg(backgroundPreset(), reason));
    setBackgroundPreset(QString());
}

QString SettingsTheme::backgroundPattern() const {
    const QString id = m_settings.value("theme/backgroundPattern", "").toString();
    return BackgroundPresets::hasPattern(id) ? id : QString();
}

void SettingsTheme::setBackgroundPattern(const QString& id) {
    if (!id.isEmpty() && !BackgroundPresets::hasPattern(id)) {
        THEME_WARN_STDERR("Background",
            QStringLiteral("Ignoring unknown background pattern id: %1").arg(id));
        return;
    }
    if (backgroundPattern() != id) {
        m_settings.setValue("theme/backgroundPattern", id);
        emit backgroundPatternChanged();
    }
}

QVariantList SettingsTheme::backgroundPresets() const {
    return BackgroundPresets::coloursAsVariantList();
}

QVariantList SettingsTheme::backgroundPatterns() const {
    return BackgroundPresets::patternsAsVariantList();
}

QVariantMap SettingsTheme::activeBackgroundPreset() const {
    return BackgroundPresets::colourToVariantMap(BackgroundPresets::colourById(backgroundPreset()));
}

QVariantMap SettingsTheme::activeBackgroundPattern() const {
    return BackgroundPresets::patternToVariantMap(BackgroundPresets::patternById(backgroundPattern()));
}

QVariantMap SettingsTheme::deriveColorsFor(const QString& colourId) const {
    const BackgroundPresets::Colour c = BackgroundPresets::colourById(colourId);
    return c.id.isEmpty() ? QVariantMap()
                          : BackgroundPresets::deriveAsVariantMap(QColor(c.value));
}

QString SettingsTheme::adjustedForContrast(const QString& foreground, const QString& background) const {
    const QColor fg(foreground);
    const QColor bg(background);
    // A bad colour shows up as itself rather than as a silent black.
    if (!fg.isValid() || !bg.isValid())
        return foreground;
    // Against the densest pattern, so the palette does not move when the pattern does.
    return BackgroundPresets::adjustForContrast(
               fg, BackgroundPresets::pageUnderDensestPattern(bg)).name();
}

QVariantMap SettingsTheme::derivedBackgroundColors() const {
    const BackgroundPresets::Colour c = BackgroundPresets::colourById(backgroundPreset());
    return c.id.isEmpty() ? QVariantMap()
                          : BackgroundPresets::deriveAsVariantMap(QColor(c.value));
}

// -- Light/Dark default palettes --

const QVariantMap& SettingsTheme::darkDefaults() {
    static const QVariantMap defaults = {
        {"backgroundColor", "#1a1a2e"},
        {"surfaceColor", "#252538"},
        {"primaryColor", "#4e85f4"},
        {"secondaryColor", "#c0c5e3"},
        {"textColor", "#ffffff"},
        {"textSecondaryColor", "#a0a8b8"},
        {"accentColor", "#e94560"},
        {"successColor", "#00cc6d"},
        {"warningColor", "#ffaa00"},
        {"highlightColor", "#ffaa00"},
        {"errorColor", "#ff4444"},
        {"borderColor", "#3a3a4e"},
        {"portalEcColor", "#26d7bb"},
        {"portalTemperatureColor", "#dd83ff"},
        {"pressureColor", "#18c37e"},
        {"pressureGoalColor", "#69fdb3"},
        {"flowColor", "#4e85f4"},
        {"flowGoalColor", "#7aaaff"},
        {"temperatureColor", "#e73249"},
        {"temperatureGoalColor", "#ffa5a6"},
        {"weightColor", "#a2693d"},
        {"weightFlowColor", "#d4a574"},
        {"resistanceColor", "#eae83d"},
        {"waterLevelColor", "#4e85f4"},
        {"dyeDoseColor", "#6F4E37"},
        {"dyeOutputColor", "#9C27B0"},
        {"dyeTdsColor", "#FF9800"},
        {"dyeEyColor", "#a2693d"},
        {"buttonDisabled", "#555555"},
        {"stopMarkerColor", "#FF6B6B"},
        {"frameMarkerColor", "#66ffffff"},
        {"modifiedIndicatorColor", "#FFCC00"},
        {"simulationIndicatorColor", "#E65100"},
        {"warningButtonColor", "#FFA500"},
        {"successButtonColor", "#2E7D32"},
        {"rowAlternateColor", "#1a1a1a"},
        {"rowAlternateLightColor", "#222222"},
        {"sourceBadgeBlueColor", "#4a90d9"},
        {"sourceBadgeGreenColor", "#4ad94a"},
        {"sourceBadgeOrangeColor", "#d9a04a"},
        {"trackOnTargetColor", "#00cc6d"},
        {"trackDriftingColor", "#f0ad4e"},
        {"trackOffTargetColor", "#e94560"},
        {"primaryContrastColor", "#ffffff"},
        {"iconColor", "#ffffff"},
        {"bottomBarColor", "#4e85f4"},
        {"actionButtonContentColor", "#ffffff"}
    };
    return defaults;
}

const QVariantMap& SettingsTheme::lightDefaults() {
    // Light palette carries the dark theme's blue-purple DNA as subtle tints
    // rather than going neutral gray — same family, different brightness.
    static const QVariantMap defaults = {
        // Core UI — blue-gray tinted backgrounds echo the navy dark theme
        {"backgroundColor", "#eef0f6"},
        {"surfaceColor", "#ffffff"},
        {"primaryColor", "#d1daee"},
        {"secondaryColor", "#8890a8"},
        {"textColor", "#1a1a2e"},
        {"textSecondaryColor", "#5d6478"},
        {"accentColor", "#d93050"},
        {"successColor", "#00a856"},
        {"warningColor", "#e69500"},
        {"highlightColor", "#e69500"},
        {"errorColor", "#d93030"},
        {"borderColor", "#c4c9d6"},
        // Chart — slightly deeper than dark-mode goal colors for white-background contrast
        {"portalEcColor", "#007d68"},
        {"portalTemperatureColor", "#872cac"},
        {"pressureColor", "#12a86b"},
        {"pressureGoalColor", "#40d898"},
        {"flowColor", "#3a6fd0"},
        {"flowGoalColor", "#6898e8"},
        {"temperatureColor", "#d42840"},
        {"temperatureGoalColor", "#f07080"},
        {"weightColor", "#8a5830"},
        {"weightFlowColor", "#c08858"},
        {"resistanceColor", "#a89800"},
        {"waterLevelColor", "#2c5fc0"},
        // DYE metadata — same across modes (strong hues work on both)
        {"dyeDoseColor", "#6F4E37"},
        {"dyeOutputColor", "#9C27B0"},
        {"dyeTdsColor", "#FF9800"},
        {"dyeEyColor", "#a2693d"},
        // UI indicators — blue-gray tinted where neutral before
        {"buttonDisabled", "#b0b5c2"},
        {"stopMarkerColor", "#e85050"},
        {"frameMarkerColor", "#40303048"},
        {"modifiedIndicatorColor", "#CC9900"},
        {"simulationIndicatorColor", "#E65100"},
        {"warningButtonColor", "#e69500"},
        {"successButtonColor", "#2E7D32"},
        // Lists — subtle blue-gray alternation
        {"rowAlternateColor", "#e8eaf2"},
        {"rowAlternateLightColor", "#e0e3ed"},
        {"sourceBadgeBlueColor", "#3a78c0"},
        {"sourceBadgeGreenColor", "#38b038"},
        {"sourceBadgeOrangeColor", "#c89030"},
        // Tracking indicators
        {"trackOnTargetColor", "#00a856"},
        {"trackDriftingColor", "#d99a00"},
        {"trackOffTargetColor", "#d93050"},
        {"primaryContrastColor", "#4e85f4"},
        {"iconColor", "#1a1a2e"},
        {"bottomBarColor", "#ffffff"},
        {"actionButtonContentColor", "#ffffff"}
    };
    return defaults;
}

// -- Theme mode --

QString SettingsTheme::themeMode() const {
    return m_settings.value("theme/mode", "dark").toString();
}

void SettingsTheme::setThemeMode(const QString& mode) {
    if (themeMode() != mode) {
        m_settings.setValue("theme/mode", mode);
        emit themeModeChanged();
        updateResolvedMode();
    }
}

void SettingsTheme::initSystemThemeDetection() {
    auto* hints = QGuiApplication::styleHints();
    if (hints) {
        connect(hints, &QStyleHints::colorSchemeChanged, this, [this]() {
            if (themeMode() == "system") {
                updateResolvedMode();
            }
        });
    }
    updateResolvedMode();
}

void SettingsTheme::updateResolvedMode() {
    bool wasDark = m_isDarkMode;
    QString mode = themeMode();

    if (mode == "light") {
        m_isDarkMode = false;
    } else if (mode == "dark") {
        m_isDarkMode = true;
    } else {
        // "system" — follow OS
        auto* hints = QGuiApplication::styleHints();
        if (hints) {
            m_isDarkMode = (hints->colorScheme() != Qt::ColorScheme::Light);
        } else {
            m_isDarkMode = true;
        }
    }

    if (wasDark != m_isDarkMode) {
        emit isDarkModeChanged();
        emit customThemeColorsChanged();       // Active palette changed
        emit activeThemeNameChanged();         // Derived from dark/lightThemeName
    }
#ifdef Q_OS_IOS
    ios_setStatusBarStyle(m_isDarkMode);
#endif
}

void SettingsTheme::setEditingPalette(const QString& palette) {
    QString p = (palette == "light") ? "light" : "dark";
    if (m_editingPalette != p) {
        m_editingPalette = p;
        emit editingPaletteChanged();
    }
}

QVariantMap SettingsTheme::paletteColors(const QString& palette) const {
    const bool light = palette == QLatin1String("light");
    const QString key = light ? QStringLiteral("theme/customColorsLight")
                              : QStringLiteral("theme/customColorsDark");
    const QVariantMap& defaults = light ? lightDefaults() : darkDefaults();

    QVariantMap result = defaults;
    QByteArray data = m_settings.value(key).toByteArray();
    if (!data.isEmpty()) {
        QJsonDocument doc = QJsonDocument::fromJson(data);
        QVariantMap stored = doc.object().toVariantMap();
        for (auto it = stored.constBegin(); it != stored.constEnd(); ++it) {
            result[it.key()] = it.value();
        }
    }
    return result;
}

void SettingsTheme::setEditingPaletteColor(const QString& colorName, const QString& colorValue) {
    setPaletteColor(m_editingPalette, colorName, colorValue);
}

void SettingsTheme::setPaletteColor(const QString& palette, const QString& colorName,
                                    const QString& colorValue) {
    const QString mode = (palette == QLatin1String("light")) ? QStringLiteral("light")
                                                               : QStringLiteral("dark");
    const QString key = mode == QLatin1String("light")
        ? QStringLiteral("theme/customColorsLight") : QStringLiteral("theme/customColorsDark");

    QByteArray data = m_settings.value(key).toByteArray();
    QJsonObject obj;
    if (!data.isEmpty()) {
        obj = QJsonDocument::fromJson(data).object();
    }
    // A background preset overrides this value, so a later explicit choice must clear
    // it or the edit looks inert. Compared against the previous value so a no-op
    // rewrite (a palette round-trip) does not drop the preset.
    const bool backgroundColorChanged =
        colorName == QLatin1String("backgroundColor") && obj.value(colorName).toString() != colorValue;

    obj[colorName] = colorValue;
    m_settings.setValue(key, QJsonDocument(obj).toJson());

    // The editor can edit the inactive palette, which must not drop the background on screen.
    const bool editingActive = (mode == QLatin1String("dark")) == m_isDarkMode;
    if (backgroundColorChanged && editingActive)
        clearBackgroundPreset("its background colour was edited in the theme editor");

    if (editingActive) {
        emit customThemeColorsChanged();
    }

    if (mode == QLatin1String("dark")) {
        if (darkThemeName() != "Custom")
            setDarkThemeName("Custom");
    } else {
        if (lightThemeName() != "Custom")
            setLightThemeName("Custom");
    }
}

// Theme settings
QVariantMap SettingsTheme::customThemeColors() const {
    const QString key = m_isDarkMode ? "theme/customColorsDark" : "theme/customColorsLight";
    const QVariantMap& defaults = m_isDarkMode ? darkDefaults() : lightDefaults();

    QVariantMap result = defaults;
    QByteArray data = m_settings.value(key).toByteArray();
    if (!data.isEmpty()) {
        QJsonDocument doc = QJsonDocument::fromJson(data);
        QVariantMap stored = doc.object().toVariantMap();
        for (auto it = stored.constBegin(); it != stored.constEnd(); ++it) {
            result[it.key()] = it.value();
        }
    }
    return result;
}

void SettingsTheme::setCustomThemeColors(const QVariantMap& colors) {
    const QString key = m_isDarkMode ? "theme/customColorsDark" : "theme/customColorsLight";
    // Same rule as setPaletteColor.
    const bool backgroundColorChanged =
        colors.contains("backgroundColor") &&
        colors.value("backgroundColor").toString() != customThemeColors().value("backgroundColor").toString();

    QJsonObject obj = QJsonObject::fromVariantMap(colors);
    m_settings.setValue(key, QJsonDocument(obj).toJson());

    if (backgroundColorChanged)
        clearBackgroundPreset("the palette's background colour was set directly");

    emit customThemeColorsChanged();
}

QString SettingsTheme::activeThemeName() const {
    return m_isDarkMode ? darkThemeName() : lightThemeName();
}

void SettingsTheme::setActiveThemeName(const QString& name) {
    if (m_isDarkMode)
        setDarkThemeName(name);
    else
        setLightThemeName(name);
}

QString SettingsTheme::darkThemeName() const {
    // Migrate from old single activeThemeName if per-mode names not set
    if (!m_settings.contains("theme/darkThemeName")) {
        QString old = m_settings.value("theme/activeName", "Default Dark").toString();
        return (old == "Default") ? "Default Dark" : old;
    }
    return m_settings.value("theme/darkThemeName", "Default Dark").toString();
}

void SettingsTheme::setDarkThemeName(const QString& name) {
    if (darkThemeName() != name) {
        m_settings.setValue("theme/darkThemeName", name);
        emit darkThemeNameChanged();
        if (m_isDarkMode)
            emit activeThemeNameChanged();
    }
}

QString SettingsTheme::lightThemeName() const {
    return m_settings.value("theme/lightThemeName", "Default Light").toString();
}

void SettingsTheme::setLightThemeName(const QString& name) {
    if (lightThemeName() != name) {
        m_settings.setValue("theme/lightThemeName", name);
        emit lightThemeNameChanged();
        if (!m_isDarkMode)
            emit activeThemeNameChanged();
    }
}

QStringList SettingsTheme::themeNames() const {
    QStringList names;
    names << "Default Dark" << "Default Light";

    QJsonArray userThemes = QJsonDocument::fromJson(
        m_settings.value("theme/userThemes", "[]").toByteArray()
    ).array();

    for (const QJsonValue& val : userThemes) {
        QString name = val.toObject()["name"].toString();
        if (!name.isEmpty())
            names << name;
    }
    return names;
}

void SettingsTheme::applyDarkTheme(const QString& name) {
    QJsonObject appearance;
    if (name == "Default Dark") {
        m_settings.remove("theme/customColorsDark");
    } else if (name == "Default Light") {
        m_settings.setValue("theme/customColorsDark",
            QJsonDocument(QJsonObject::fromVariantMap(lightDefaults())).toJson());
    } else {
        QJsonArray userThemes = QJsonDocument::fromJson(
            m_settings.value("theme/userThemes", "[]").toByteArray()
        ).array();
        for (const QJsonValue& val : userThemes) {
            QJsonObject obj = val.toObject();
            if (obj["name"].toString() == name) {
                if (obj.contains("colorsDark"))
                    m_settings.setValue("theme/customColorsDark",
                        QJsonDocument(obj["colorsDark"].toObject()).toJson());
                else
                    m_settings.remove("theme/customColorsDark");
                appearance = obj.value(QStringLiteral("appearance")).toObject();
                break;
            }
        }
    }
    const bool changed = (darkThemeName() != name);
    setDarkThemeName(name);
    // A theme carries its own background colour, so the later choice wins. Guards:
    //   changed      — a combo box emits activated() on re-picking the selected entry.
    //   m_isDarkMode — only the dark palette changed; the background colour is global.
    if (changed && m_isDarkMode) {
        clearBackgroundPreset("dark theme changed, and it carries its own background colour");
        applySavedAppearance(appearance);
    }
    if (m_isDarkMode)
        emit customThemeColorsChanged();
}

void SettingsTheme::applyLightTheme(const QString& name) {
    QJsonObject appearance;
    if (name == "Default Light") {
        m_settings.remove("theme/customColorsLight");
    } else if (name == "Default Dark") {
        m_settings.setValue("theme/customColorsLight",
            QJsonDocument(QJsonObject::fromVariantMap(darkDefaults())).toJson());
    } else {
        QJsonArray userThemes = QJsonDocument::fromJson(
            m_settings.value("theme/userThemes", "[]").toByteArray()
        ).array();
        for (const QJsonValue& val : userThemes) {
            QJsonObject obj = val.toObject();
            if (obj["name"].toString() == name) {
                if (obj.contains("colorsLight"))
                    m_settings.setValue("theme/customColorsLight",
                        QJsonDocument(obj["colorsLight"].toObject()).toJson());
                else
                    m_settings.remove("theme/customColorsLight");
                appearance = obj.value(QStringLiteral("appearance")).toObject();
                break;
            }
        }
    }
    const bool changed = (lightThemeName() != name);
    setLightThemeName(name);
    if (changed && !m_isDarkMode) {
        clearBackgroundPreset("light theme changed, and it carries its own background colour");
        applySavedAppearance(appearance);
    }
    if (!m_isDarkMode)
        emit customThemeColorsChanged();
}

QString SettingsTheme::activeShader() const {
    return m_settings.value("theme/activeShader", "").toString();
}

void SettingsTheme::setActiveShader(const QString& shader) {
    if (activeShader() != shader) {
        m_settings.setValue("theme/activeShader", shader);
        emit activeShaderChanged();
    }
}

// Known parameter names per effect (for const-correct enumeration)
static const QMap<QString, QStringList>& knownEffectParams() {
    static const QMap<QString, QStringList> params = [] {
        QStringList names;
        for (const auto& parameter : ThemeEditorOptions::shaderParameters())
            names.append(QString::fromLatin1(parameter.id));
        return QMap<QString, QStringList>{{QStringLiteral("crt"), names}};
    }();
    return params;
}

QVariantMap SettingsTheme::shaderParams() const {
    return effectParams(activeShader());
}

void SettingsTheme::setShaderParam(const QString& name, double value) {
    setEffectParam(activeShader(), name, value);
}

QVariantMap SettingsTheme::effectParams(const QString& effectId) const {
    if (effectId.isEmpty()) return {};
    const auto& allParams = knownEffectParams();
    if (!allParams.contains(effectId)) return {};

    QVariantMap params;
    for (const QString& name : allParams[effectId]) {
        const QString key = "shader/" + effectId + "/" + name;
        if (m_settings.contains(key))
            params[name] = m_settings.value(key).toDouble();
    }
    return params;
}

void SettingsTheme::setEffectParam(const QString& effectId, const QString& name, double value) {
    if (effectId.isEmpty()) return;
    const QString key = "shader/" + effectId + "/" + name;
    double current = m_settings.value(key, -99999.0).toDouble();
    if (qAbs(current - value) > 0.0001) {
        m_settings.setValue(key, value);
        emit shaderParamsChanged();
    }
}

QJsonObject SettingsTheme::screenEffectJson() const {
    QJsonObject result;
    result["active"] = activeShader();

    QJsonObject effects;
    const auto& allParams = knownEffectParams();
    for (auto it = allParams.begin(); it != allParams.end(); ++it) {
        QVariantMap params = effectParams(it.key());
        if (!params.isEmpty()) {
            effects[it.key()] = QJsonObject::fromVariantMap(params);
        }
    }
    result["effects"] = effects;
    return result;
}

void SettingsTheme::applyScreenEffect(const QJsonObject& screenEffect) {
    QString active = screenEffect["active"].toString();
    setActiveShader(active);

    QJsonObject effects = screenEffect["effects"].toObject();
    for (auto it = effects.begin(); it != effects.end(); ++it) {
        QString effectId = it.key();
        QJsonObject params = it.value().toObject();
        for (auto pit = params.begin(); pit != params.end(); ++pit) {
            setEffectParam(effectId, pit.key(), pit.value().toDouble());
        }
    }
}

double SettingsTheme::screenBrightness() const {
    return m_settings.value("theme/screenBrightness", 1.0).toDouble();
}

void SettingsTheme::setScreenBrightness(double brightness) {
    double clamped = qBound(0.0, brightness, 1.0);
    if (qAbs(screenBrightness() - clamped) > 0.001) {
        m_settings.setValue("theme/screenBrightness", clamped);

#ifdef Q_OS_ANDROID
        float androidBrightness = (clamped < 0.01) ? 0.01f : static_cast<float>(clamped);
        QNativeInterface::QAndroidApplication::runOnAndroidMainThread([androidBrightness]() {
            QJniObject activity = QNativeInterface::QAndroidApplication::context();
            if (activity.isValid()) {
                QJniObject window = activity.callObjectMethod(
                    "getWindow", "()Landroid/view/Window;");
                if (window.isValid()) {
                    QJniObject params = window.callObjectMethod(
                        "getAttributes", "()Landroid/view/WindowManager$LayoutParams;");
                    if (params.isValid()) {
                        params.setField<jfloat>("screenBrightness", androidBrightness);
                        window.callMethod<void>("setAttributes",
                            "(Landroid/view/WindowManager$LayoutParams;)V",
                            params.object());
                    }
                }
            }
        });
#endif

        emit screenBrightnessChanged();
    }
}

void SettingsTheme::resetThemeToDefault() {
    m_settings.remove("theme/customColorsDark");
    m_settings.remove("theme/customColorsLight");
    setDarkThemeName("Default Dark");
    setLightThemeName("Default Light");
    emit customThemeColorsChanged();
}

// Font size customization
namespace {
// Set from main.cpp before the QML engine is created; read-only thereafter.
QString g_bundledFontFamily;
QString g_symbolFontFamily;
}

void SettingsTheme::setBundledFontFamily(const QString& family) { g_bundledFontFamily = family; }
QString SettingsTheme::bundledFontFamily() { return g_bundledFontFamily; }
void SettingsTheme::setSymbolFontFamily(const QString& family) { g_symbolFontFamily = family; }
QString SettingsTheme::symbolFontFamily() { return g_symbolFontFamily; }

const QMap<QString, SettingsTheme::FontRole>& SettingsTheme::fontRoles() {
    return ThemeFonts::roles();
}

const QMap<QString, int>& SettingsTheme::fontSizeDefaults() {
    return ThemeFonts::sizeDefaults();
}

QVariantMap SettingsTheme::effectiveFontSizes() const {
    const QVariantMap overrides = customFontSizes();
    QVariantMap effective;
    for (auto it = fontSizeDefaults().constBegin(); it != fontSizeDefaults().constEnd(); ++it) {
        const int stored = overrides.value(it.key()).toInt();
        effective[it.key()] = stored > 0 ? stored : it.value();
    }
    return effective;
}

QVariantMap SettingsTheme::fontSizeOverrides() const {
    const QVariantMap overrides = customFontSizes();
    QVariantMap changed;
    for (auto it = fontSizeDefaults().constBegin(); it != fontSizeDefaults().constEnd(); ++it) {
        const int stored = overrides.value(it.key()).toInt();
        // > 0 filters unset/garbage.
        if (stored > 0 && stored != it.value())
            changed[it.key()] = stored;
    }
    return changed;
}

QVariantMap SettingsTheme::customFontSizes() const {
    const QByteArray data = m_settings.value("theme/customFontSizes").toByteArray();
    if (data.isEmpty()) {
        return QVariantMap();
    }
    // Unchecked, a corrupt blob reads as "no overrides" silently, and the next
    // setFontSize() writes over every other override.
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(data, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        FONT_WARN_STDERR("Overrides",
            QStringLiteral("Stored font-size overrides are corrupt at offset %1: %2 — falling "
                           "back to default sizes. The stored value will be overwritten on the "
                           "next font-size change.")
                .arg(err.offset).arg(err.errorString()));
        return QVariantMap();
    }
    return doc.object().toVariantMap();
}

void SettingsTheme::setCustomFontSizes(const QVariantMap& sizes) {
    QJsonObject obj = QJsonObject::fromVariantMap(sizes);
    m_settings.setValue("theme/customFontSizes", QJsonDocument(obj).toJson());
    emit customFontSizesChanged();
}

void SettingsTheme::setFontSize(const QString& fontName, int size) {
    // POST /api/theme/font bypasses the editor's sliders, and an unbounded value
    // (timerSize 100000) renders the app unusable.
    auto it = fontRoles().constFind(fontName);
    if (it == fontRoles().constEnd()) {
        FONT_WARN_STDERR("Overrides",
            QStringLiteral("Ignoring unknown font role: %1").arg(fontName));
        return;
    }
    const int clamped = std::clamp(size, it->min, it->max);
    if (clamped != size)
        FONT_WARN_STDERR("Overrides", QStringLiteral("Clamped %1 %2 -> %3")
                                          .arg(fontName).arg(size).arg(clamped));

    QVariantMap sizes = customFontSizes();
    sizes[fontName] = clamped;
    setCustomFontSizes(sizes);
}

void SettingsTheme::resetFontSizesToDefault() {
    m_settings.remove("theme/customFontSizes");
    emit customFontSizesChanged();
}

void SettingsTheme::setCurrentPageColors(const QStringList& colors) {
    if (m_currentPageColors != colors) {
        m_currentPageColors = colors;
        emit currentPageColorsChanged();
    }
}

void SettingsTheme::flashThemeColor(const QString& colorName) {
    if (m_flashTimer) {
        m_flashTimer->stop();
        m_flashTimer->deleteLater();
        m_flashTimer = nullptr;
    }

    m_flashColorName = colorName;
    m_flashPhase = 1;
    emit flashColorNameChanged();
    emit flashPhaseChanged();

    m_flashTimer = new QTimer(this);
    m_flashTimer->setInterval(130);
    connect(m_flashTimer, &QTimer::timeout, this, [this]() {
        m_flashPhase++;
        if (m_flashPhase > 6) {
            m_flashTimer->stop();
            m_flashTimer->deleteLater();
            m_flashTimer = nullptr;
            m_flashColorName.clear();
            m_flashPhase = 0;
            emit flashColorNameChanged();
        }
        emit flashPhaseChanged();
    });
    m_flashTimer->start();
}

QVariantList SettingsTheme::getPresetThemes() const {
    QVariantList themes;

    QVariantMap defaultDark;
    defaultDark["name"] = "Default Dark";
    defaultDark["primaryColor"] = "#4e85f4";
    defaultDark["isBuiltIn"] = true;
    themes.append(defaultDark);

    QVariantMap defaultLight;
    defaultLight["name"] = "Default Light";
    defaultLight["primaryColor"] = "#d1daee";
    defaultLight["isBuiltIn"] = true;
    themes.append(defaultLight);

    QJsonArray userThemes = QJsonDocument::fromJson(
        m_settings.value("theme/userThemes", "[]").toByteArray()
    ).array();

    for (const QJsonValue& val : userThemes) {
        QJsonObject obj = val.toObject();
        QVariantMap theme;
        theme["name"] = obj["name"].toString();
        // Read from colorsDark (new format) or colors (old format)
        QJsonObject colors = obj.contains("colorsDark") ? obj["colorsDark"].toObject() : obj["colors"].toObject();
        theme["primaryColor"] = colors["primaryColor"].toString();
        theme["isBuiltIn"] = false;
        themes.append(theme);
    }

    return themes;
}

bool SettingsTheme::applyPresetTheme(const QString& name) {
    if (name == "Default" || name == "Default Dark") {
        // Only reset the dark palette — preserve user's custom light palette
        m_settings.remove("theme/customColorsDark");
        setActiveShader("");
        setDarkThemeName("Default Dark");
        clearBackgroundPreset("a theme was applied, and it carries its own background colour");
        // Switch to dark mode (skip if already resolved to dark, e.g. "system" on a dark OS)
        if (!m_isDarkMode) {
            setThemeMode("dark");
        } else if (themeMode() != "dark" && themeMode() != "system") {
            setThemeMode("dark");
        } else {
            emit customThemeColorsChanged();  // Palette changed, mode didn't
        }
        return true;
    }
    if (name == "Default Light") {
        // Only reset the light palette — preserve user's custom dark palette
        m_settings.remove("theme/customColorsLight");
        setActiveShader("");
        setLightThemeName("Default Light");
        clearBackgroundPreset("a theme was applied, and it carries its own background colour");
        // Switch to light mode (skip if already resolved to light, e.g. "system" on a light OS)
        if (m_isDarkMode) {
            setThemeMode("light");
        } else if (themeMode() != "light" && themeMode() != "system") {
            setThemeMode("light");
        } else {
            emit customThemeColorsChanged();  // Palette changed, mode didn't
        }
        return true;
    }

    QJsonArray userThemes = QJsonDocument::fromJson(
        m_settings.value("theme/userThemes", "[]").toByteArray()
    ).array();

    for (const QJsonValue& val : userThemes) {
        QJsonObject obj = val.toObject();
        if (obj["name"].toString() == name) {
            if (obj.contains("colorsDark")) {
                m_settings.setValue("theme/customColorsDark",
                    QJsonDocument(obj["colorsDark"].toObject()).toJson());
            } else {
                m_settings.remove("theme/customColorsDark");
            }
            if (obj.contains("colorsLight")) {
                m_settings.setValue("theme/customColorsLight",
                    QJsonDocument(obj["colorsLight"].toObject()).toJson());
            } else {
                m_settings.remove("theme/customColorsLight");
            }
            // Old presets carry no screen effect.
            if (obj.contains("screenEffect"))
                applyScreenEffect(obj["screenEffect"].toObject());
            else
                setActiveShader("");
            setDarkThemeName(name);
            setLightThemeName(name);
            clearBackgroundPreset("a theme was applied, and it carries its own background colour");
            applySavedAppearance(obj.value(QStringLiteral("appearance")).toObject());
            emit customThemeColorsChanged();
            return true;
        }
    }

    return false;
}

void SettingsTheme::saveCurrentTheme(const QString& name) {
    if (name.isEmpty() || name == "Default" || name == "Default Dark" || name == "Default Light") {
        return;
    }

    QJsonArray userThemes = QJsonDocument::fromJson(
        m_settings.value("theme/userThemes", "[]").toByteArray()
    ).array();

    for (int i = static_cast<int>(userThemes.size()) - 1; i >= 0; --i) {
        if (userThemes[i].toObject()["name"].toString() == name) {
            userThemes.removeAt(i);
        }
    }

    QJsonObject newTheme;
    newTheme["name"] = name;

    QByteArray darkData = m_settings.value("theme/customColorsDark").toByteArray();
    if (!darkData.isEmpty())
        newTheme["colorsDark"] = QJsonDocument::fromJson(darkData).object();
    else
        newTheme["colorsDark"] = QJsonObject::fromVariantMap(darkDefaults());

    QByteArray lightData = m_settings.value("theme/customColorsLight").toByteArray();
    if (!lightData.isEmpty())
        newTheme["colorsLight"] = QJsonDocument::fromJson(lightData).object();
    else
        newTheme["colorsLight"] = QJsonObject::fromVariantMap(lightDefaults());

    newTheme["screenEffect"] = screenEffectJson();
    newTheme["appearance"] = savedAppearance();
    userThemes.append(newTheme);

    m_settings.setValue("theme/userThemes", QJsonDocument(userThemes).toJson(QJsonDocument::Compact));
    setDarkThemeName(name);
    setLightThemeName(name);
    emit themeNamesChanged();
}

void SettingsTheme::deleteUserTheme(const QString& name) {
    if (name == "Default Dark" || name == "Default Light") {
        return;
    }

    QJsonArray userThemes = QJsonDocument::fromJson(
        m_settings.value("theme/userThemes", "[]").toByteArray()
    ).array();

    for (qsizetype i = userThemes.size() - 1; i >= 0; --i) {
        if (userThemes[i].toObject()["name"].toString() == name) {
            userThemes.removeAt(i);
        }
    }

    m_settings.setValue("theme/userThemes", QJsonDocument(userThemes).toJson(QJsonDocument::Compact));
    emit themeNamesChanged();

    if (darkThemeName() == name)
        applyDarkTheme("Default Dark");
    if (lightThemeName() == name)
        applyLightTheme("Default Light");
}

static QString hslColor(double h, double s, double l) {
    h = fmod(h, 360.0);
    if (h < 0) h += 360.0;
    s = qBound(0.0, s, 100.0);
    l = qBound(0.0, l, 100.0);

    double c = (1.0 - qAbs(2.0 * l / 100.0 - 1.0)) * s / 100.0;
    double x = c * (1.0 - qAbs(fmod(h / 60.0, 2.0) - 1.0));
    double m = l / 100.0 - c / 2.0;

    double r, g, b;
    if (h < 60) { r = c; g = x; b = 0; }
    else if (h < 120) { r = x; g = c; b = 0; }
    else if (h < 180) { r = 0; g = c; b = x; }
    else if (h < 240) { r = 0; g = x; b = c; }
    else if (h < 300) { r = x; g = 0; b = c; }
    else { r = c; g = 0; b = x; }

    int ri = qRound((r + m) * 255);
    int gi = qRound((g + m) * 255);
    int bi = qRound((b + m) * 255);

    return QString("#%1%2%3")
        .arg(ri, 2, 16, QChar('0'))
        .arg(gi, 2, 16, QChar('0'))
        .arg(bi, 2, 16, QChar('0'));
}

QVariantMap SettingsTheme::generatePalette(double baseHue, double baseSat, double baseLight) const {
    QVariantMap palette;

    // Color harmony: different hues for different roles
    const double complementary = baseHue + 180.0;
    const double triadic1 = baseHue + 120.0;
    const double triadic2 = baseHue + 240.0;
    const double splitComp1 = baseHue + 150.0;
    const double splitComp2 = baseHue + 210.0;
    const double analogous1 = baseHue + 30.0;
    const double analogous2 = baseHue - 30.0;

    double sat = qBound(60.0, baseSat, 100.0);
    double light = qBound(45.0, baseLight, 65.0);

    // Core UI colors
    palette["primaryColor"] = hslColor(baseHue, sat, light);
    palette["accentColor"] = hslColor(complementary, sat, light);
    palette["secondaryColor"] = hslColor(analogous1, sat * 0.7, 60.0);

    // Backgrounds: any color, any brightness
    double bgLight = 5.0 + fmod(baseHue, 60.0);  // 5-65%
    double surfLight = 10.0 + fmod(baseHue * 1.5, 50.0);  // 10-60%
    palette["backgroundColor"] = hslColor(complementary, 60.0 + fmod(baseSat, 30.0), bgLight);
    palette["surfaceColor"] = hslColor(triadic1, 55.0 + fmod(baseSat, 35.0), surfLight);
    palette["borderColor"] = hslColor(triadic2, 70.0, 40.0 + fmod(baseHue, 30.0));

    // Text: dark on a light background, light on a dark one
    double textLight = (bgLight > 40.0) ? 10.0 : 95.0;
    double textSecLight = (bgLight > 40.0) ? 25.0 : 70.0;
    palette["textColor"] = hslColor(analogous2, 15.0, textLight);
    palette["textSecondaryColor"] = hslColor(analogous1, 20.0, textSecLight);

    // Status colors - tinted versions of semantic colors
    palette["successColor"] = hslColor(140.0 + (baseHue * 0.1), 80.0, 50.0);
    palette["warningColor"] = hslColor(35.0 + (baseHue * 0.1), 90.0, 55.0);
    palette["errorColor"] = hslColor(fmod(360.0 + baseHue * 0.1, 360.0), 75.0, 55.0);

    // Chart colors - spread across the wheel using golden angle from different starting points
    const double goldenAngle = 137.5;
    palette["pressureColor"] = hslColor(triadic1 + goldenAngle * 0, 80.0, 55.0);
    palette["flowColor"] = hslColor(triadic2 + goldenAngle * 1, 80.0, 55.0);
    palette["temperatureColor"] = hslColor(complementary + goldenAngle * 2, 80.0, 55.0);
    palette["weightColor"] = hslColor(splitComp1 + goldenAngle * 3, 65.0, 50.0);

    // Goal variants - lighter, desaturated versions of chart colors
    palette["pressureGoalColor"] = hslColor(triadic1 + goldenAngle * 0, 55.0, 75.0);
    palette["flowGoalColor"] = hslColor(triadic2 + goldenAngle * 1, 55.0, 75.0);
    palette["temperatureGoalColor"] = hslColor(complementary + goldenAngle * 2, 55.0, 75.0);

    // Weight flow - lighter variant of weight color (same relationship as goal colors)
    palette["weightFlowColor"] = hslColor(splitComp1 + goldenAngle * 3, 55.0, 70.0);

    // Water level - analogous to flow color
    palette["waterLevelColor"] = hslColor(analogous1 + goldenAngle * 2, 70.0, 55.0);
    palette["portalEcColor"] = hslColor(complementary + goldenAngle * 3, 75.0, 55.0);
    palette["portalTemperatureColor"] = hslColor(complementary + goldenAngle * 4, 70.0, 65.0);

    // Highlight color - analogous to warning for attention-drawing
    palette["highlightColor"] = palette["warningColor"];

    // DYE measurement colors - spread using golden angle from split-complementary
    palette["dyeDoseColor"] = hslColor(splitComp2 + goldenAngle * 0, 50.0, 40.0);
    palette["dyeOutputColor"] = hslColor(splitComp2 + goldenAngle * 1, 65.0, 50.0);
    palette["dyeTdsColor"] = hslColor(splitComp2 + goldenAngle * 2, 75.0, 55.0);
    palette["dyeEyColor"] = hslColor(splitComp2 + goldenAngle * 3, 55.0, 45.0);

    // Button states
    palette["buttonDisabled"] = hslColor(baseHue, 10.0, 35.0);

    // UI indicator colors - derived from status colors
    palette["stopMarkerColor"] = hslColor(fmod(360.0 + baseHue * 0.1, 360.0), 70.0, 65.0);  // Error-ish but lighter
    palette["modifiedIndicatorColor"] = hslColor(50.0 + (baseHue * 0.1), 85.0, 55.0);  // Yellow-ish
    palette["simulationIndicatorColor"] = hslColor(25.0 + (baseHue * 0.1), 85.0, 50.0);  // Orange-ish
    palette["warningButtonColor"] = palette["warningColor"];
    palette["successButtonColor"] = hslColor(140.0 + (baseHue * 0.1), 70.0, 35.0);  // Darker success

    // Frame markers - semi-transparent overlay, adapts to background brightness
    palette["frameMarkerColor"] = (bgLight > 40.0) ? "#66000000" : "#66ffffff";

    // Row alternate backgrounds - very dark/light variants of background
    double rowLight = qBound(3.0, bgLight - 5.0, 15.0);
    palette["rowAlternateColor"] = hslColor(complementary, 20.0, rowLight);
    palette["rowAlternateLightColor"] = hslColor(complementary, 15.0, rowLight + 5.0);

    // Source badge colors - 3 distinct hues spread across the wheel
    palette["sourceBadgeBlueColor"] = hslColor(baseHue + 210.0, 65.0, 55.0);   // Cool tone
    palette["sourceBadgeGreenColor"] = hslColor(baseHue + 90.0, 65.0, 55.0);   // Green-ish
    palette["sourceBadgeOrangeColor"] = hslColor(baseHue + 330.0, 65.0, 55.0); // Warm tone

    // Primary contrast: by the primary's relative luminance
    QColor primary(palette["primaryColor"].toString());
    double lum = 0.2126 * primary.redF() + 0.7152 * primary.greenF() + 0.0722 * primary.blueF();
    palette["primaryContrastColor"] = (lum > 0.4) ? "#1a1a2e" : "#ffffff";

    // Derived colors
    palette["focusColor"] = palette["primaryColor"];
    palette["shadowColor"] = "#40000000";

    return palette;
}
