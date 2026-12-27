#include "settings_graph.h"

namespace {
// Renaming a storage key would silently discard every user's saved choice for that trace.
constexpr QLatin1String kKeyShowPortalEc{"graph/showPortalEc"};
constexpr QLatin1String kKeyShowPortalTemperature{"graph/showPortalTemperature"};
constexpr QLatin1String kKeyShowPressure{"graph/showPressure"};
constexpr QLatin1String kKeyShowFlow{"graph/showFlow"};
constexpr QLatin1String kKeyShowTemperature{"graph/showTemperature"};
constexpr QLatin1String kKeyShowWeight{"graph/showWeight"};
constexpr QLatin1String kKeyShowWeightFlow{"graph/showWeightFlow"};
constexpr QLatin1String kKeyShowResistance{"graph/showResistance"};
constexpr QLatin1String kKeyShowConductance{"graph/showConductance"};
constexpr QLatin1String kKeyShowConductanceDerivative{"graph/showConductanceDerivative"};
constexpr QLatin1String kKeyShowDarcyResistance{"graph/showDarcyResistance"};
constexpr QLatin1String kKeyShowTemperatureMix{"graph/showTemperatureMix"};
constexpr QLatin1String kKeyShowTemperatureMixGoal{"graph/showTemperatureMixGoal"};
constexpr QLatin1String kKeyShowSteamPressure{"steamGraph/showPressure"};
constexpr QLatin1String kKeyShowSteamFlow{"steamGraph/showFlow"};
constexpr QLatin1String kKeyShowSteamTemperature{"steamGraph/showTemperature"};
constexpr QLatin1String kKeyAdvancedMode{"shotReview/advancedMode"};
constexpr QLatin1String kKeyShowStepEndings{"graph/showStepEndings"};
constexpr QLatin1String kKeyPriorShot{"graph/priorShot"};
constexpr QLatin1String kKeyFlowMultiplier{"graph/flowMultiplier"};
constexpr QLatin1String kKeyRightAxisMode{"graph/rightAxisMode"};

// Superseded by rightAxisMode. Still read, never written — see resolveRightAxisMode().
constexpr QLatin1String kKeyLegacyShowWeightAxis{"graph/showWeightAxis"};
}  // namespace

SettingsGraph::SettingsGraph(QObject* parent) : QObject(parent)
{
    // Step endings were part of advanced curves before they had their own option, so start
    // from what this user was seeing.
    if (!m_settings.contains(kKeyShowStepEndings))
        m_settings.setValue(kKeyShowStepEndings, advancedMode());
    if (!m_settings.contains(kKeyPriorShot))
        m_settings.setValue(kKeyPriorShot, advancedMode() ? QStringLiteral("best") : QStringLiteral("off"));

#define WATCH_TRACE(Getter, Setter, Key, Default, Signal) connect(this, &SettingsGraph::Signal, this, &SettingsGraph::snapshotChanged);
    DECENZA_GRAPH_TRACES(WATCH_TRACE)
#undef WATCH_TRACE
#define WATCH_STEAM_TRACE(Getter, Setter, Key, Default, Signal) connect(this, &SettingsGraph::Signal, this, &SettingsGraph::snapshotChanged);
    DECENZA_STEAM_GRAPH_TRACES(WATCH_STEAM_TRACE)
#undef WATCH_STEAM_TRACE
    connect(this, &SettingsGraph::advancedModeChanged, this, &SettingsGraph::snapshotChanged);
    connect(this, &SettingsGraph::showStepEndingsChanged, this, &SettingsGraph::snapshotChanged);
    connect(this, &SettingsGraph::priorShotChanged, this, &SettingsGraph::snapshotChanged);
    connect(this, &SettingsGraph::flowMultiplierChanged, this, &SettingsGraph::snapshotChanged);
    connect(this, &SettingsGraph::rightAxisModeChanged, this, &SettingsGraph::snapshotChanged);
}

QVariantMap SettingsGraph::snapshot() const
{
    QVariantMap values;
#define PROJECT_TRACE(Getter, Setter, Key, Default, Signal) values.insert(QStringLiteral(#Getter), Getter());
    DECENZA_GRAPH_TRACES(PROJECT_TRACE)
#undef PROJECT_TRACE
#define PROJECT_STEAM_TRACE(Getter, Setter, Key, Default, Signal) values.insert(QStringLiteral(#Getter), Getter());
    DECENZA_STEAM_GRAPH_TRACES(PROJECT_STEAM_TRACE)
#undef PROJECT_STEAM_TRACE
    values.insert(QStringLiteral("advancedMode"), advancedMode());
    values.insert(QStringLiteral("showStepEndings"), showStepEndings());
    values.insert(QStringLiteral("priorShot"), priorShot());
    values.insert(QStringLiteral("flowMultiplier"), flowMultiplier());
    values.insert(QStringLiteral("rightAxisMode"), rightAxisMode());
    return values;
}

bool SettingsGraph::readBool(QLatin1String key, bool defaultValue) const {
    const QVariant v = m_settings.value(key);
    if (!v.isValid()) return defaultValue;
    // Same coercion as Settings::boolValue(): the INI backend used on Android/Linux/iOS
    // round-trips booleans as the strings "true"/"false", and JavaScript reads "false" as
    // truthy. Doing it here keeps QML from having to.
    return v.toBool();
}

void SettingsGraph::writeBool(QLatin1String key, bool defaultValue, bool value,
                              void (SettingsGraph::*signal)()) {
    // Compare against the property's REAL default, so writing its own default while the key
    // is unset emits nothing: every graph, the legend, the inspect bar and the last-shot
    // chart's cache key re-evaluate on a change.
    if (readBool(key, defaultValue) == value) return;
    m_settings.setValue(key, value);
    emit(this->*signal)();
}

#define DECENZA_GRAPH_BOOL(Getter, Setter, Key, Default, Signal)      \
    bool SettingsGraph::Getter() const {                             \
        return readBool(Key, Default);                               \
    }                                                                \
    void SettingsGraph::Setter(bool show) {                          \
        writeBool(Key, Default, show, &SettingsGraph::Signal);       \
    }

DECENZA_GRAPH_TRACES(DECENZA_GRAPH_BOOL)
#define DECENZA_STEAM_GRAPH_BOOL(Getter, Setter, Key, Default, Signal) \
    bool SettingsGraph::Getter() const { return readBool(Key, Default); } \
    void SettingsGraph::Setter(bool show) { writeBool(Key, Default, show, &SettingsGraph::Signal); }
DECENZA_STEAM_GRAPH_TRACES(DECENZA_STEAM_GRAPH_BOOL)
#undef DECENZA_STEAM_GRAPH_BOOL

bool SettingsGraph::advancedMode() const {
    return readBool(kKeyAdvancedMode, false);
}

void SettingsGraph::setAdvancedMode(bool enabled) {
    writeBool(kKeyAdvancedMode, false, enabled, &SettingsGraph::advancedModeChanged);
}

bool SettingsGraph::showStepEndings() const {
    return readBool(kKeyShowStepEndings, false);
}

void SettingsGraph::setShowStepEndings(bool show) {
    writeBool(kKeyShowStepEndings, false, show, &SettingsGraph::showStepEndingsChanged);
}

QString SettingsGraph::priorShot() const {
    const QString choice = m_settings.value(kKeyPriorShot).toString();
    return GraphPreferences::priorShotChoices().contains(choice) ? choice : QStringLiteral("off");
}

void SettingsGraph::setPriorShot(const QString& choice) {
    if (priorShot() == choice || !GraphPreferences::priorShotChoices().contains(choice)) return;
    m_settings.setValue(kKeyPriorShot, choice);
    emit priorShotChanged();
}

#undef DECENZA_GRAPH_BOOL

int SettingsGraph::resolveFlowMultiplier(const QVariant& stored) {
    // Go through toInt()'s ok flag rather than trusting the QVariant's type: the INI backend
    // hands numbers back as strings, and a bare toInt() turns anything unparseable into 0.
    bool ok = false;
    const int value = stored.toInt(&ok);
    if (!ok) return kFlowMultiplierDefault;
    if (value < kFlowMultiplierMin || value > kFlowMultiplierMax) return kFlowMultiplierDefault;
    return value;
}

int SettingsGraph::flowMultiplier() const {
    return resolveFlowMultiplier(m_settings.value(kKeyFlowMultiplier));
}

void SettingsGraph::setFlowMultiplier(int multiplier) {
    const int resolved = resolveFlowMultiplier(multiplier);
    if (flowMultiplier() == resolved) return;
    m_settings.setValue(kKeyFlowMultiplier, resolved);
    emit flowMultiplierChanged();
}

QString SettingsGraph::resolveRightAxisMode(const QVariant& storedMode,
                                            const QVariant& legacyShowWeightAxis) {
    const QString mode = storedMode.toString();
    if (mode == kRightAxisWeight || mode == kRightAxisTemperature || mode == kRightAxisFlow) {
        return mode;
    }
    // No usable mode. Fall back to whatever the superseded boolean said, so an existing
    // user's choice survives the upgrade without anything being written.
    if (legacyShowWeightAxis.isValid()) {
        return legacyShowWeightAxis.toBool() ? kRightAxisWeight : kRightAxisTemperature;
    }
    return kRightAxisWeight;
}

QString SettingsGraph::rightAxisMode() const {
    return resolveRightAxisMode(m_settings.value(kKeyRightAxisMode),
                                m_settings.value(kKeyLegacyShowWeightAxis));
}

void SettingsGraph::setRightAxisMode(const QString& mode) {
    // Resolve rather than store blind: a caller passing an unrecognised mode would otherwise
    // persist a value that every subsequent read silently rewrites to weight.
    const QString resolved = resolveRightAxisMode(mode, QVariant());
    if (rightAxisMode() == resolved) return;
    m_settings.setValue(kKeyRightAxisMode, resolved);
    emit rightAxisModeChanged();
}

QString SettingsGraph::nextRightAxisMode(const QString& current) {
    if (current == kRightAxisWeight) return kRightAxisTemperature;
    if (current == kRightAxisTemperature) return kRightAxisFlow;
    return kRightAxisWeight;
}
