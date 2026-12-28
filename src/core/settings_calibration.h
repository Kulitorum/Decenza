#pragma once

#include <QObject>
#include "appsettings.h"
#include <QString>
#include <QStringList>
#include <QVector>
#include <QList>
#include <QPair>
#include <QJsonArray>
#include <QJsonObject>
#include <QHash>
#include <functional>

class Settings;

// Split from Settings (issue #860). The Settings pointer is non-owning and used only
// for scaleType() and dye()'s cached basket identity.
//
// SCALE AND BASKET KEY RESOLUTION — read this before adding a SAW call site.
//
// In the per-(profile, scale, basket) reads, an empty scaleType or basketKey resolves
// to the current one; that is the answer every other consumer gets.
//
// The basket is in the key because measured post-stop drip differs about 2x between
// baskets on one profile and scale, so a single model per (profile, scale) predicts one
// basket's drip for all of them. Evidence and the rejected alternatives are in the
// openspec change `key-saw-learning-by-basket`.
//
// Pass a value when you genuinely mean a SPECIFIC pool rather than the current one.
// The case that must never be converted to resolution is the learning path: main.cpp
// latches the key at shot start and passes it back ~40 s later, so a scale swapped
// mid-shot still trains the pool that made the prediction. Other callers that pass
// an explicit key merely already hold the resolved value.
//
// The rule is NOT applied to the per-scale-only entry points — globalSawBootstrapLag,
// setGlobalSawBootstrapLag, sensorLag, isSawConverged, sawLearningEntries. They keep a
// required key, so `isSawConverged("")` still silently means the empty pool while
// `sawLearnedLagFor(p)` resolves: those five are internal/bootstrap paths whose callers
// always have a concrete key in hand, and sensorLag is static so it has no instance to
// resolve from. If you add a NEW caller of one of them, pass currentScaleType() explicitly.
//
// Resolution is the DEFAULT because consumers that derived the key themselves disagreed:
// the learner wrote one pool while the Calibration tab displayed another and the AI
// advisor reported a third.
class SettingsCalibration : public QObject {
    Q_OBJECT

    // Flow calibration
    Q_PROPERTY(double flowCalibrationMultiplier READ flowCalibrationMultiplier WRITE setFlowCalibrationMultiplier NOTIFY flowCalibrationMultiplierChanged FINAL)
    Q_PROPERTY(bool autoFlowCalibration READ autoFlowCalibration WRITE setAutoFlowCalibration NOTIFY autoFlowCalibrationChanged FINAL)
    Q_PROPERTY(int perProfileFlowCalVersion READ perProfileFlowCalVersion NOTIFY perProfileFlowCalibrationChanged FINAL)

    // SAW (Stop-at-Weight) learning
    Q_PROPERTY(double sawLearnedLag READ sawLearnedLag NOTIFY sawLearnedLagChanged FINAL)

public:
    explicit SettingsCalibration(Settings* owner, QObject* parent = nullptr);

    // Flow calibration
    double flowCalibrationMultiplier() const;
    void setFlowCalibrationMultiplier(double multiplier);
    bool autoFlowCalibration() const;
    void setAutoFlowCalibration(bool enabled);
    // Persistence bounds for a per-profile multiplier: the widest range auto-cal can
    // produce (kCalibrationMin/kCalibrationMax in MainController), not the tighter
    // firmware-version ceiling it applies on top. Public so settings import and
    // calibration action=set_profile_flow can pre-check and report WHY a value was refused.
    static constexpr double kProfileFlowCalMin = 0.5;
    static constexpr double kProfileFlowCalMax = 2.7;

    double profileFlowCalibration(const QString& profileFilename) const;
    bool setProfileFlowCalibration(const QString& profileFilename, double multiplier);
    Q_INVOKABLE void clearProfileFlowCalibration(const QString& profileFilename);
    Q_INVOKABLE double effectiveFlowCalibration(const QString& profileFilename) const;
    Q_INVOKABLE bool hasProfileFlowCalibration(const QString& profileFilename) const;
    QJsonObject allProfileFlowCalibrations() const;
    int perProfileFlowCalVersion() const { return m_perProfileFlowCalVersion; }

    // Pending ideals per profile; a full batch's median updates C. The batch size lives
    // here because MainController::computeAutoFlowCalibration commits on it and
    // calibration action=get_profile_flow reports progress against it.
    static constexpr qsizetype kFlowCalBatchSize = 5;
    QVector<double> flowCalPendingIdeals(const QString& profileFilename) const;
    void appendFlowCalPendingIdeal(const QString& profileFilename, double ideal);
    void clearFlowCalPendingIdeals(const QString& profileFilename);

    // Consecutive shots on this profile rejected for a reason that RECURS. Counted: no
    // scale, no steady window, a window that missed its frame's target, machine and
    // scale disagreeing, mixed pump modes, no start-latch. Transient rejections neither
    // increment nor reset; a successful accumulate resets.
    //
    // The pending-ideal count alone cannot tell "this profile is new" from "every shot
    // is rejected and always will be" (a pressure-capped D-Flow on too fine a grind).
    int flowCalRejectedShots(const QString& profileFilename) const;
    QString flowCalLastRejectionReason(const QString& profileFilename) const;
    void noteFlowCalRejection(const QString& profileFilename, const QString& reason);
    void clearFlowCalRejections(const QString& profileFilename);

    // SAW (Stop-at-Weight) learning
    double sawLearnedLag() const;

    // Falls back to global bootstrap / per-scale data until the triple graduates. Empty
    // profile = the legacy global pool.
    Q_INVOKABLE double sawLearnedLagFor(const QString& profileFilename,
                                        const QString& scaleType = QString(),
                                        const QString& basketKey = QString()) const;
    double getExpectedDripFor(const QString& profileFilename, const QString& scaleType,
                              double currentFlowRate,
                              const QString& basketKey = QString()) const;
    QList<QPair<double, double>> sawLearningEntriesFor(const QString& profileFilename,
                                                       const QString& scaleType,
                                                       int maxEntries,
                                                       const QString& basketKey = QString()) const;

    Q_INVOKABLE QString sawModelSource(const QString& profileFilename,
                                       QString scaleType = QString(),
                                       const QString& basketKey = QString()) const;

    // Must NOT resolve (see the class comment). The basket is latched too: an equipment
    // switch before settling completes would otherwise file the entry under the wrong basket.
    void addSawLearningPoint(double drip, double flowRate, QString scaleType, double overshoot,
                             const QString& profileFilename = QString(),
                             const QString& basketKey = QString());
    // Wipes EVERY saw/* key, the basket-seed flag, and (via sawLearningResetRequested)
    // the hot-water offset.
    Q_INVOKABLE void resetSawLearning();

    // Every basket bucket for the pair plus their pending batches.
    Q_INVOKABLE void resetSawLearningForProfile(const QString& profileFilename, const QString& scaleType);

    // Anything to clear in ANY basket, regardless of which tier is winning: a bucket can
    // hold data while the bootstrap or the global pool outranks it.
    Q_INVOKABLE bool hasSawLearningForProfile(const QString& profileFilename,
                                             const QString& scaleType = QString()) const;

    // SAW learning is portable across devices, unlike the machine-specific flow
    // calibration. Empty object = nothing learned.
    QJsonObject sawLearningExport() const;
    void sawLearningImport(const QJsonObject& o);

    QJsonArray perProfileSawHistory(const QString& profileFilename,
                                    const QString& scaleType = QString(),
                                    const QString& basketKey = QString()) const;

    // Brand + model lowercased, runs of non-alphanumerics collapsed to '-'. Both empty
    // yields kNoBasketKey, which a real basket can never produce ("(" and ")" are not
    // alphanumeric).
    static QString sawBasketKey(const QString& brand, const QString& model);

    Q_INVOKABLE QString currentBasketKey() const;

    // For new (profile, scale) pairs without graduated history.
    double globalSawBootstrapLag(const QString& scaleType) const;
    void setGlobalSawBootstrapLag(const QString& scaleType, double lag);

    // Seconds. The first-shot SAW default before learning kicks in.
    static double sensorLag(const QString& scaleType);

    bool isSawConverged(QString scaleType) const;

    // Called by Settings::factoryReset() after clearing the underlying store.
    void invalidateCache();

    // Most recent first.
    QList<QPair<double, double>> sawLearningEntries(QString scaleType, int maxEntries) const;

    // Returns the serving scale's type-id, or empty when none is connected. Installed by
    // MachineState, the only object that tracks the serving scale, and cleared in its
    // destructor. A pull rather than a pushed value: the serving scale changes at a dozen
    // call sites, so a pushed value would go stale the first time one was missed. It
    // returns raw identity only; the vocabulary test and saved-scale fallback stay here.
    void setServingScaleTypeProvider(std::function<QString()> provider);

    // The serving scale when connected AND in the canonical ScaleTypeIds vocabulary,
    // otherwise the saved primary, normalized. FlowScale reports "flow" and is always
    // isConnected(), so the vocabulary check stops every scale-less shot opening a
    // "flow" pool.
    QString currentScaleType() const;

signals:
    void flowCalibrationMultiplierChanged();
    void autoFlowCalibrationChanged();
    void perProfileFlowCalibrationChanged();
    void sawLearnedLagChanged();

    // Settings forwards this to SettingsBrew; sub-objects do not call into other domains.
    void sawLearningResetRequested();

private:
#ifdef DECENZA_TESTING
    friend class tst_SawSettings;
#endif
    void ensureSawCacheLoaded() const;
    void savePerProfileFlowCalMap(const QJsonObject& map);

    // INVARIANT: all writes route through savePerProfileSawHistoryMap() /
    // savePerProfileSawBatchMap() to keep the cache and QSettings in sync.
    // On a parse failure, quarantines the raw bytes under "<key>.corrupt" (+ ".corruptAt").
    // That quarantine is also the PERSISTED gate the one-time basket seed checks, so it will
    // not close over a store emptied by corruption, even on a later clean launch.
    QJsonObject loadSawMap(const QString& settingsKey) const;
    QJsonObject loadPerProfileSawHistoryMap() const;
    void savePerProfileSawHistoryMap(const QJsonObject& map);
    QJsonObject loadPerProfileSawBatchMap() const;
    void savePerProfileSawBatchMap(const QJsonObject& map);
    // The per-basket key: "<profile>::<scaleId>::<basketKey>". Its two-segment sibling
    // below is the SAME string every build before basket keying wrote, which is how the
    // seed spots data it has not carried yet. There is no legacy READ tier; segment count
    // marks un-migrated data, not a tier.
    static QString sawPairKey(const QString& profileFilename, const QString& scaleType,
                              const QString& basketKey);
    static QString sawLegacyPairKey(const QString& profileFilename, const QString& scaleType);
    void addSawPerPairEntry(double drip, double flowRate, const QString& scaleType,
                            double overshoot, const QString& profileFilename,
                            const QString& basketKey);
    void recomputeGlobalSawBootstrap(const QString& scaleType);

    // Explicit keys are normalized; empty resolves.
    QString resolveScaleKey(const QString& explicitKey) const;

    // Unlike resolveScaleKey, uses an explicit key VERBATIM, so it must already be
    // sawBasketKey() output or it opens a bucket no reader finds. Empty resolves.
    QString resolveBasketKey(const QString& explicitKey) const;

    // This triple's committed medians, or empty.
    QJsonArray graduatedPairHistory(const QString& profileFilename, const QString& scaleType,
                                    const QString& basketKey) const;

    Settings* m_owner = nullptr;
    std::function<QString()> m_servingScaleType;
    // Logs the non-canonical-scale diagnostic once per distinct scale.
    mutable QString m_warnedNonCanonicalScale;
    mutable AppSettings m_settings;

    // Read on every weight sample, so the JSON is not re-parsed each time.
    mutable QJsonArray m_sawHistoryCache;
    mutable bool m_sawHistoryCacheDirty = true;
    mutable int m_sawConvergedCache = -1;  // -1 = unknown, 0 = no, 1 = yes
    mutable QString m_sawConvergedScaleType;

    int m_perProfileFlowCalVersion = 0;  // Bumped to trigger QML rebind
    mutable QJsonObject m_perProfileFlowCalCache;
    mutable bool m_perProfileFlowCalCacheValid = false;

    mutable QJsonObject m_perProfileSawHistoryCache;
    mutable bool m_perProfileSawHistoryCacheValid = false;
    mutable QJsonObject m_perProfileSawBatchCache;
    mutable bool m_perProfileSawBatchCacheValid = false;
};
