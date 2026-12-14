#pragma once

#include <QObject>
#include <QVector>
#include <QPointF>
#include <QVariantList>
#include <memory>

#include "flowcalibrationmath.h"

class ShotHistoryStorage;
class SettingsCalibration;
class DE1Device;
struct ShotRecord;

class FlowCalibrationModel : public QObject {
    Q_OBJECT

    Q_PROPERTY(double multiplier READ multiplier WRITE setMultiplier NOTIFY multiplierChanged)
    Q_PROPERTY(QVariantList flowData READ flowData NOTIFY dataChanged)
    Q_PROPERTY(QVariantList originalFlowData READ originalFlowData NOTIFY dataChanged)
    Q_PROPERTY(quint64 shotListRevision READ shotListRevision NOTIFY navigationChanged)
    Q_PROPERTY(QVariantList weightFlowData READ weightFlowData NOTIFY dataChanged)
    Q_PROPERTY(QVariantList pressureData READ pressureData NOTIFY dataChanged)
    Q_PROPERTY(double maxTime READ maxTime NOTIFY dataChanged)
    Q_PROPERTY(QString shotInfo READ shotInfo NOTIFY dataChanged)
    Q_PROPERTY(bool hasPreviousShot READ hasPreviousShot NOTIFY navigationChanged)
    Q_PROPERTY(bool hasNextShot READ hasNextShot NOTIFY navigationChanged)
    Q_PROPERTY(int shotCount READ shotCount NOTIFY navigationChanged)
    Q_PROPERTY(int currentShotIndex READ currentShotIndex NOTIFY navigationChanged)
    Q_PROPERTY(bool hasData READ hasData NOTIFY dataChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    // 0 = unknown (pre-migration-39, imported, or a dev fake), never to be shown as 1.0.
    Q_PROPERTY(double shotRecordedMultiplier READ shotRecordedMultiplier NOTIFY dataChanged)
    // So QML does not re-type the sentinel's threshold.
    Q_PROPERTY(bool shotMultiplierRecorded READ shotMultiplierRecorded NOTIFY dataChanged)

public:
    explicit FlowCalibrationModel(QObject* parent = nullptr);
    ~FlowCalibrationModel() override;

    void setStorage(ShotHistoryStorage* storage);
    void setSettings(SettingsCalibration* settings);
    void setDevice(DE1Device* device);

    double multiplier() const { return m_multiplier; }
    void setMultiplier(double m);

    QVariantList flowData() const;
    QVariantList originalFlowData() const;
    quint64 shotListRevision() const { return m_shotListRevision; }
    QVariantList weightFlowData() const;
    QVariantList pressureData() const;
    double maxTime() const { return m_maxTime; }
    QString shotInfo() const { return m_shotInfo; }
    bool hasPreviousShot() const { return m_currentIndex > 0; }
    bool hasNextShot() const { return m_currentIndex >= 0 && m_currentIndex < m_shotIds.size() - 1; }
    int shotCount() const { return static_cast<int>(m_shotIds.size()); }
    int currentShotIndex() const { return m_currentIndex; }
    bool hasData() const { return !m_originalFlow.isEmpty(); }
    QString errorMessage() const { return m_errorMessage; }
    bool loading() const { return m_loading; }
    double shotRecordedMultiplier() const { return m_shotMultiplier; }
    bool shotMultiplierRecorded() const { return m_shotMultiplier > FlowCalibrationMath::kRecordedMultiplierEpsilon; }

    Q_INVOKABLE void loadRecentShots();
    Q_INVOKABLE void previousShot();
    Q_INVOKABLE void nextShot();
    Q_INVOKABLE void selectShot(int index);
    Q_INVOKABLE void save();

signals:
    void multiplierChanged();
    void dataChanged();
    void navigationChanged();
    void errorChanged();
    void loadingChanged();

private:
    void loadCurrentShot();
    void applyShotRecord(const ShotRecord& record);
    void recalculateFlow();
    void setLoading(bool loading);
    QVariantList pointsToVariant(const QVector<QPointF>& points) const;

    ShotHistoryStorage* m_storage = nullptr;
    SettingsCalibration* m_settings = nullptr;
    DE1Device* m_device = nullptr;

    QVector<qint64> m_shotIds;
    quint64 m_shotListRevision = 0;
    int m_currentIndex = -1;
    double m_multiplier = 1.0;
    double m_shotMultiplier = 0.0;
    bool m_loading = false;
    std::shared_ptr<bool> m_destroyed = std::make_shared<bool>(false);

    QVector<QPointF> m_originalFlow;
    QVector<QPointF> m_recalculatedFlow;
    QVector<QPointF> m_weightFlowRate;
    QVector<QPointF> m_pressure;
    double m_maxTime = 60.0;
    QString m_shotInfo;
    QString m_errorMessage;
};
