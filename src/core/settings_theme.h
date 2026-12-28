#pragma once

#include <QMap>
#include <QObject>
#include <QSet>
#include <QPointer>
#include "appsettings.h"
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QJsonObject>
#include "themefonts.h"

class BackgroundImageCatalog;
class SettingsTheme : public QObject {
    Q_OBJECT

    // Theme palette
    Q_PROPERTY(QVariantMap customThemeColors READ customThemeColors WRITE setCustomThemeColors NOTIFY customThemeColorsChanged FINAL)
    Q_PROPERTY(QString activeThemeName READ activeThemeName WRITE setActiveThemeName NOTIFY activeThemeNameChanged FINAL)
    Q_PROPERTY(QString darkThemeName READ darkThemeName WRITE setDarkThemeName NOTIFY darkThemeNameChanged FINAL)
    Q_PROPERTY(QString lightThemeName READ lightThemeName WRITE setLightThemeName NOTIFY lightThemeNameChanged FINAL)
    Q_PROPERTY(QStringList themeNames READ themeNames NOTIFY themeNamesChanged FINAL)
    // An OPTION rather than a theme: glassiness is orthogonal to light/dark.
    Q_PROPERTY(bool glassChrome READ glassChrome WRITE setGlassChrome NOTIFY glassChromeChanged FINAL)
    Q_PROPERTY(double screenBrightness READ screenBrightness WRITE setScreenBrightness NOTIFY screenBrightnessChanged FINAL)
    Q_PROPERTY(QVariantMap customFontSizes READ customFontSizes WRITE setCustomFontSizes NOTIFY customFontSizesChanged FINAL)
    // A PROPERTY, not an invokable: a Q_INVOKABLE call registers no binding dependency,
    // so a binding would never re-run when a slider moves.
    Q_PROPERTY(QVariantMap effectiveFontSizes READ effectiveFontSizes NOTIFY customFontSizesChanged FINAL)

    // Empty if registration failed. Lets Theme.qml state the family on every font role
    // instead of relying on application-font inheritance (#1537).
    Q_PROPERTY(QString bundledFontFamily READ bundledFontFamily CONSTANT FINAL)

    // Chained after bundledFontFamily in Theme's font roles. Empty when registration
    // failed, which Theme must treat as "omit it": an empty string in a families list
    // resolves to the application default and reinstates the host-font fallback.
    Q_PROPERTY(QString symbolFontFamily READ symbolFontFamily CONSTANT FINAL)

    // Theme mode (light/dark/system)
    Q_PROPERTY(QString themeMode READ themeMode WRITE setThemeMode NOTIFY themeModeChanged FINAL)
    Q_PROPERTY(bool isDarkMode READ isDarkMode NOTIFY isDarkModeChanged FINAL)
    Q_PROPERTY(QString editingPalette READ editingPalette WRITE setEditingPalette NOTIFY editingPaletteChanged FINAL)

    // Absolute filesystem path (add-custom-background), from the screensaver media
    // library (ScreensaverVideoManager). Same image in light and dark mode.
    Q_PROPERTY(QUrl backgroundImageUrl READ backgroundImageUrl NOTIFY backgroundImagePathChanged FINAL)
    Q_PROPERTY(QString backgroundImagePath READ backgroundImagePath WRITE setBackgroundImagePath NOTIFY backgroundImagePathChanged FINAL)

    // A BackgroundPresets id. Setting it or backgroundImagePath clears the other. Not a
    // qrc: path in backgroundImagePath because ScreensaverVideoManager clears that when
    // its backing file is deleted, and a preset has none.
    Q_PROPERTY(QString backgroundPreset READ backgroundPreset WRITE setBackgroundPreset NOTIFY backgroundPresetChanged FINAL)

    // "none", "colour", "image" or "shot". Read-only on purpose: the setters each set
    // it themselves, and a writable source could be "image" with no path, which no
    // renderer can draw. Existing installs are migrated by derivation on read.
    Q_PROPERTY(QString backgroundSource READ backgroundSource NOTIFY backgroundSourceChanged FINAL)

    // A property of the chosen ENTRY, not a mirror of shotReview/advancedMode: that
    // toggle inspects one shot and must not repaint the whole app.
    Q_PROPERTY(bool backgroundShotAdvanced READ backgroundShotAdvanced NOTIFY backgroundSourceChanged FINAL)

    // A SECOND axis rather than a property of each colour. Not drawn over an image or
    // a shot chart; kept stored so returning to a colour restores it.
    Q_PROPERTY(QString backgroundPattern READ backgroundPattern WRITE setBackgroundPattern NOTIFY backgroundPatternChanged FINAL)

    Q_PROPERTY(QVariantList backgroundPresets READ backgroundPresets CONSTANT FINAL)
    Q_PROPERTY(QVariantList backgroundPatterns READ backgroundPatterns CONSTANT FINAL)

    // Empty when none.
    Q_PROPERTY(QVariantMap activeBackgroundPreset READ activeBackgroundPreset NOTIFY backgroundPresetChanged FINAL)
    Q_PROPERTY(QVariantMap activeBackgroundPattern READ activeBackgroundPattern NOTIFY backgroundPatternChanged FINAL)

    // Computed in C++ (BackgroundPresets::derive) so the contrast tests measure the
    // shipped arithmetic rather than a copy. Empty when no colour is selected.
    Q_PROPERTY(QVariantMap derivedBackgroundColors READ derivedBackgroundColors NOTIFY backgroundPresetChanged FINAL)

    // Screen shaders
    Q_PROPERTY(QString activeShader READ activeShader WRITE setActiveShader NOTIFY activeShaderChanged FINAL)
    Q_PROPERTY(QVariantMap shaderParams READ shaderParams NOTIFY shaderParamsChanged FINAL)

    // Theme flash (in-memory only, for identifying colors on device)
    Q_PROPERTY(QString flashColorName READ flashColorName NOTIFY flashColorNameChanged FINAL)
    Q_PROPERTY(int flashPhase READ flashPhase NOTIFY flashPhaseChanged FINAL)

    // Colors detected on the current page (set from QML tree walker)
    Q_PROPERTY(QStringList currentPageColors READ currentPageColors WRITE setCurrentPageColors NOTIFY currentPageColorsChanged FINAL)

public:
    explicit SettingsTheme(QObject* parent = nullptr);

    QVariantMap customThemeColors() const;
    void setCustomThemeColors(const QVariantMap& colors);

    QString activeThemeName() const;
    void setActiveThemeName(const QString& name);

    QString darkThemeName() const;
    void setDarkThemeName(const QString& name);
    QString lightThemeName() const;
    void setLightThemeName(const QString& name);
    QStringList themeNames() const;
    Q_INVOKABLE void applyDarkTheme(const QString& name);
    Q_INVOKABLE void applyLightTheme(const QString& name);

    QString themeMode() const;
    void setThemeMode(const QString& mode);
    bool isDarkMode() const { return m_isDarkMode; }
    void initSystemThemeDetection();

    QString editingPalette() const { return m_editingPalette; }
    void setEditingPalette(const QString& palette);

    QString backgroundImagePath() const;
    QUrl backgroundImageUrl() const;
    Q_INVOKABLE QUrl localImageUrl(const QString& path) const;
    void setBackgroundImagePath(const QString& path);

    QString backgroundPreset() const;
    void setBackgroundPreset(const QString& id);

    QString backgroundSource() const;
    bool backgroundShotAdvanced() const;
    QJsonObject savedAppearance() const;
    void applySavedAppearance(const QJsonObject& appearance);
    void setBackgroundImageCatalog(BackgroundImageCatalog* catalog);
    // `advanced` picks Last Shot (Advanced) over Last Shot.
    Q_INVOKABLE void selectShotChartBackground(bool advanced);
    Q_INVOKABLE void clearBackground();

    QString backgroundPattern() const;
    void setBackgroundPattern(const QString& id);
    QVariantList backgroundPresets() const;
    QVariantList backgroundPatterns() const;
    QVariantMap activeBackgroundPreset() const;
    QVariantMap activeBackgroundPattern() const;
    QVariantMap derivedBackgroundColors() const;
    // For the chooser's preview of a colour not yet applied.
    Q_INVOKABLE QVariantMap deriveColorsFor(const QString& colourId) const;
    // Hex strings rather than QColor so this header stays QtCore-only.
    Q_INVOKABLE QString adjustedForContrast(const QString& foreground,
                                            const QString& background) const;
    QVariantMap paletteColors(const QString& palette) const;
    Q_INVOKABLE void setEditingPaletteColor(const QString& colorName, const QString& colorValue);
    void setPaletteColor(const QString& palette, const QString& colorName,
                         const QString& colorValue);

    static const QVariantMap& darkDefaults();
    static const QVariantMap& lightDefaults();

    bool glassChrome() const;
    void setGlassChrome(bool enabled);

    QString activeShader() const;
    void setActiveShader(const QString& shader);
    QVariantMap shaderParams() const;
    Q_INVOKABLE void setShaderParam(const QString& name, double value);
    Q_INVOKABLE QVariantMap effectParams(const QString& effectId) const;
    Q_INVOKABLE void setEffectParam(const QString& effectId, const QString& name, double value);
    QJsonObject screenEffectJson() const;
    void applyScreenEffect(const QJsonObject& screenEffect);

    Q_INVOKABLE void resetThemeToDefault();
    Q_INVOKABLE QVariantList getPresetThemes() const;
    // MCP theme action=apply and POST /api/theme/preset take an arbitrary name and must check
    // the result; SettingsThemesTab.qml can ignore it. Not [[nodiscard]]: see
    // ProfileManager::loadProfile.
    Q_INVOKABLE bool applyPresetTheme(const QString& name);
    Q_INVOKABLE void saveCurrentTheme(const QString& name);
    Q_INVOKABLE void deleteUserTheme(const QString& name);
    Q_INVOKABLE QVariantMap generatePalette(double hue, double saturation, double lightness) const;

    // Bounds live here, not only in the web editor's sliders, so they are enforced
    // wherever a value can be written.
    using FontRole = ThemeFonts::FontRole;

    // The ONLY declaration: QML roles, the web editor and its bounds all read it.
    static const QMap<QString, FontRole>& fontRoles();
    static const QMap<QString, int>& fontSizeDefaults();

    // Set once from main.cpp after font registration. Static because SettingsTheme is
    // not constructed yet at that point.
    static void setBundledFontFamily(const QString& family);
    static QString bundledFontFamily();
    static void setSymbolFontFamily(const QString& family);
    static QString symbolFontFamily();

    QVariantMap customFontSizes() const;
    QVariantMap effectiveFontSizes() const;
    // A stored value equal to the default is not an override.
    QVariantMap fontSizeOverrides() const;
    void setCustomFontSizes(const QVariantMap& sizes);
    Q_INVOKABLE void setFontSize(const QString& fontName, int size);
    Q_INVOKABLE void resetFontSizesToDefault();

    QString flashColorName() const { return m_flashColorName; }
    int flashPhase() const { return m_flashPhase; }
    Q_INVOKABLE void flashThemeColor(const QString& colorName);

    QStringList currentPageColors() const { return m_currentPageColors; }
    void setCurrentPageColors(const QStringList& colors);

    double screenBrightness() const;
    void setScreenBrightness(double brightness);

signals:
    void customThemeColorsChanged();
    void activeThemeNameChanged();
    void darkThemeNameChanged();
    void lightThemeNameChanged();
    void themeNamesChanged();
    void themeModeChanged();
    void isDarkModeChanged();
    void editingPaletteChanged();
    void backgroundImagePathChanged();
    void backgroundPresetChanged();
    void backgroundPatternChanged();
    void backgroundSourceChanged();
    void glassChromeChanged();
    void activeShaderChanged();
    void shaderParamsChanged();
    void customFontSizesChanged();
    void flashColorNameChanged();
    void flashPhaseChanged();
    void currentPageColorsChanged();
    void screenBrightnessChanged();

private:
    void restoreProvidedBackgroundImage();
    BackgroundImageCatalog* m_backgroundImageCatalog = nullptr;
    QPointer<QObject> m_backgroundImageCatalogOwner;
    // Several unrelated actions clear it, so it records which one did.
    void clearBackgroundPreset(const char* reason);
    // The ONE place the stored source key is written; emits nothing.
    void storeBackgroundSource(const QString& source);
    // Without backgroundSource()'s derivation: the write paths need what is on disk,
    // which the public getter has already derived away.
    QString storedBackgroundSource() const;
    // Emit iff the DERIVED source differs from `before`; the stored key and the
    // derived value move independently.
    void notifyBackgroundSourceChanged(const QString& before);
    // So the unknown-id warning fires once, not on every read of a hot const getter.
    mutable QSet<QString> m_warnedUnknownIds;
    void updateResolvedMode();

    mutable AppSettings m_settings;
    bool m_isDarkMode = true;
    QString m_editingPalette = "dark";

    QString m_flashColorName;
    int m_flashPhase = 0;
    QTimer* m_flashTimer = nullptr;

    QStringList m_currentPageColors;
};
