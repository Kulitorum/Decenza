#pragma once

#include <QObject>
#include <QDateTime>
#include <QStringList>
#include "core/appsettings.h"
#include "network/steamhealthsnapshot.h"

class SteamDataModel;

struct SteamSessionSummary {
    QDateTime timestamp;
    double avgPressure = 0.0;      // bar, after 2s trim
    double peakPressure = 0.0;     // bar, after 2s trim
    double avgTemperature = 0.0;   // °C
    double peakTemperature = 0.0;  // °C
    int steamFlow = 0;             // setting at time of session (0.01 mL/s units)
    int steamTemperature = 0;      // setting at time of session (°C)
    int durationSeconds = 0;       // actual session duration
};

class SteamHealthTracker : public QObject {
    Q_OBJECT

    // Registered in src/core/contextsingletons_qml.h (QML_FOREIGN singleton), not here:
    // this header is compiled into test targets that link no Qt6::Qml.

public:
    // So the calibration screen can explain why trends are not yet available.
    //
    //   Empty                   — no sessions recorded (fresh install / manual reset)
    //   EstablishingInitial     — 1..4 sessions, collecting first baseline
    //   EstablishingAfterReset  — 1..4 sessions since an auto-reset trimmed
    //                             history after a detected pressure drop
    //                             (likely descale / steam-wand clean)
    //   Ready                   — 5+ sessions; trend detection is active
    enum BaselineState {
        Empty,
        EstablishingInitial,
        EstablishingAfterReset,
        Ready,
    };
    Q_ENUM(BaselineState)

    Q_PROPERTY(int sessionCount READ sessionCount NOTIFY sessionHistoryChanged)
    Q_PROPERTY(double baselinePressure READ baselinePressure NOTIFY sessionHistoryChanged)
    Q_PROPERTY(double baselineTemperature READ baselineTemperature NOTIFY sessionHistoryChanged)
    Q_PROPERTY(double currentPressure READ currentPressure NOTIFY sessionHistoryChanged)
    Q_PROPERTY(double currentTemperature READ currentTemperature NOTIFY sessionHistoryChanged)
    Q_PROPERTY(bool hasData READ hasData NOTIFY sessionHistoryChanged)
    Q_PROPERTY(double pressureThreshold READ pressureThreshold NOTIFY sessionHistoryChanged)
    Q_PROPERTY(double temperatureThreshold READ temperatureThreshold CONSTANT)
    Q_PROPERTY(int minSessionsForTrend READ minSessionsForTrend CONSTANT)
    Q_PROPERTY(BaselineState baselineState READ baselineState NOTIFY sessionHistoryChanged)
    Q_PROPERTY(QStringList activeWarningKinds READ activeWarningKinds NOTIFY warningSnapshotChanged)
    Q_PROPERTY(QString activeWarningSessionId READ activeWarningSessionId NOTIFY warningSnapshotChanged)
    Q_PROPERTY(bool activeSession READ activeSession NOTIFY warningSnapshotChanged)

    explicit SteamHealthTracker(QObject* parent = nullptr);

    int sessionCount() const { return m_sessionCount; }
    double baselinePressure() const { return m_baselinePressure; }
    double baselineTemperature() const { return m_baselineTemperature; }
    double currentPressure() const { return m_currentPressure; }
    double currentTemperature() const { return m_currentTemperature; }
    bool hasData() const { return m_sessionCount >= MIN_SESSIONS_FOR_TREND; }
    double pressureThreshold() const { return m_baselinePressure > 0 ? qMin(m_baselinePressure * PRESSURE_WARN_MULTIPLIER, PRESSURE_HARD_LIMIT) : PRESSURE_HARD_LIMIT; }
    double temperatureThreshold() const { return TEMPERATURE_THRESHOLD; }
    double trendProgressThreshold() const { return TREND_PROGRESS_THRESHOLD; }
    // How far the last session is from the baseline toward the warning level, 0 to 1.
    double pressureProgress() const { return progress(m_baselinePressure, m_currentPressure, pressureThreshold()); }
    double temperatureProgress() const { return progress(m_baselineTemperature, m_currentTemperature, TEMPERATURE_THRESHOLD); }
    int minSessionsForTrend() const { return MIN_SESSIONS_FOR_TREND; }
    BaselineState baselineState() const;
    QStringList activeWarningKinds() const;
    QString activeWarningSessionId() const { return m_warningSnapshot.sessionId; }
    bool activeSession() const { return m_warningSnapshot.sessionActive; }
    SteamHealthSnapshot::Snapshot warningSnapshot() const { return m_warningSnapshot; }

    // Warning state is scoped to one actual flowing steam cycle, not to a QML
    // page or remote client. Active warnings survive cycle end until the next
    // cycle begins so a late page activation can still display them.
    void beginSession();
    void endSession();

    void onSample(double pressure, double temperature);

    // Called when the steaming phase ends.
    void onSessionComplete(SteamDataModel* model, int steamFlowSetting, int steamTempSetting);

    // Reset threshold latches without clearing the warning state for late page activation.
    void resetSession();

    Q_INVOKABLE void clearHistory();

signals:
    // Live warnings (emitted at most once per session)
    void pressureTooHigh();
    void temperatureTooHigh();

    // Post-session warnings
    void descaleWarning();
    void temperatureWarning(const QString& message);
    void scaleBuildupWarning(const QString& message);

    void sessionHistoryChanged();
    void warningSnapshotChanged();

private:
    static double progress(double baseline, double current, double warnLevel)
    {
        return warnLevel > baseline ? qBound(0.0, (current - baseline) / (warnLevel - baseline), 1.0) : 0.0;
    }

    // To REFERENCE_FLOW. Clamped to 0.1 bar so extreme flows cannot give a negative baseline.
    double normalizePressure(double avgPressure, int steamFlow) const;

    QList<SteamSessionSummary> loadHistory() const;
    void saveHistory(const QList<SteamSessionSummary>& history);
    void checkTrend(QList<SteamSessionSummary>& history, int steamFlow, int steamTemp);
    void updateCachedStats(const QList<SteamSessionSummary>& history, int steamTemp);
    void recordWarning(SteamHealthSnapshot::Kind kind, const QString& message = {});

    AppSettings m_settings;
    int m_sessionCount = 0;
    int m_lastWarnedSession = -99;  // Warning cooldown: session count when last warned

    // Cached baseline/current stats (for QML property access without JSON parse)
    double m_baselinePressure = 0.0;
    double m_baselineTemperature = 0.0;
    double m_currentPressure = 0.0;
    double m_currentTemperature = 0.0;
    int m_lastSteamTemp = 0;

    // Live warning flags (reset per session)
    bool m_pressureWarningEmitted = false;
    bool m_temperatureWarningEmitted = false;
    SteamHealthSnapshot::Snapshot m_warningSnapshot;

    // Persisted. The auto-reset trim fires only when the NEXT session also drops, so a
    // one-off outlier (partial-full boiler, normalization edge case) cannot wipe history.
    bool m_pendingAutoReset = false;

    // Set by an auto-reset trim, cleared at MIN_SESSIONS_FOR_TREND.
    bool m_establishingAfterReset = false;

    // Thresholds
    static constexpr double PRESSURE_HARD_LIMIT = 8.0;      // bar — absolute safety net for live onSample() check
    static constexpr double PRESSURE_WARN_MULTIPLIER = 3.0;  // warn when pressure reaches this multiple of baseline
    static constexpr double TEMPERATURE_THRESHOLD = 180.0;   // °C
    static constexpr int CLOG_SAMPLE_THRESHOLD = 10;         // samples exceeding threshold
    static constexpr int MIN_SAMPLES_FOR_ANALYSIS = 30;
    static constexpr int MIN_DURATION_FOR_ANALYSIS = 20;     // minimum seconds — filters aborted cycles
    static constexpr int MIN_SESSIONS_FOR_TREND = 5;
    static constexpr int MAX_HISTORY_SIZE = 150;
    static constexpr double TREND_PROGRESS_THRESHOLD = 0.6;   // warn at 60% of the way from baseline to warn level
    static constexpr double AUTO_RESET_DROP_THRESHOLD = 0.3;  // fraction of range, likely a descale
    static constexpr int AUTO_RESET_KEEP_SESSIONS = 2;       // the two triggering sessions
    static constexpr double TRIM_SECONDS = 2.0;
    static constexpr int REFERENCE_FLOW = 150;               // 1.5 mL/s — normalization reference
    static constexpr double PRESSURE_PER_FLOW_UNIT = 0.012;  // bar per 0.01 mL/s (from RO-water baseline data)
    static constexpr double CLEAN_NORMALIZED_PRESSURE = 3.0;  // bar at reference flow on a clean machine (conservative, covers 110V/220V variance)
    static constexpr int WARN_COOLDOWN_SESSIONS = 5;         // re-warn at most every N sessions
};
