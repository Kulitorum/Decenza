#pragma once

#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <QVector>

class FastLineRenderer;

class SteamDataModel : public QObject {
    Q_OBJECT

    Q_PROPERTY(double maxTime READ maxTime NOTIFY maxTimeChanged)
    Q_PROPERTY(double rawTime READ rawTime NOTIFY rawTimeChanged)
    Q_PROPERTY(int sampleCount READ sampleCount NOTIFY rawTimeChanged)
    Q_PROPERTY(qint64 revision READ revision NOTIFY revisionChanged)
    Q_PROPERTY(QVariantList flowGoalPoints READ flowGoalPoints NOTIFY flowGoalPointsChanged)

public:
    explicit SteamDataModel(QObject* parent = nullptr);
    ~SteamDataModel();

    double maxTime() const { return m_maxTime; }
    double rawTime() const { return m_rawTime; }
    int sampleCount() const { return static_cast<int>(m_pressurePoints.size()); }
    qint64 revision() const { return m_revision; }

    // Paired Wasm client only; native ingestion uses clear/add*.
    bool replaceSnapshot(qint64 revision, double rawTime,
                         const QVector<QPointF>& pressure,
                         const QVector<QPointF>& flow,
                         const QVector<QPointF>& temperature,
                         const QVector<QPointF>& flowGoals);

    bool appendSnapshot(qint64 baseRevision, qint64 revision, double rawTime,
                        const QVector<QPointF>& pressure, const QVector<QPointF>& flow,
                        const QVector<QPointF>& temperature,
                        const QVector<QPointF>* flowGoals = nullptr);

    // Bound straight to LineSeries.values.
    QVariantList flowGoalPoints() const;

    Q_INVOKABLE void registerFastSeries(FastLineRenderer* pressure, FastLineRenderer* flow,
                                         FastLineRenderer* temperature);

    // Skip the first TRIM_SECONDS: pressure is intentionally high at start.
    double averagePressure() const;
    double peakPressure() const;
    double averageTemperature() const;
    double peakTemperature() const;

    const QVector<QPointF>& pressureData() const { return m_pressurePoints; }
    const QVector<QPointF>& flowData() const { return m_flowPoints; }
    const QVector<QPointF>& temperatureData() const { return m_temperaturePoints; }

public slots:
    void clear();

    // Chart update deferred to the flush timer.
    void addSample(double time, double pressure, double flow, double temperature);
    void addFlowGoalPoint(double time, double flowGoal);

signals:
    void cleared();
    void maxTimeChanged();
    void rawTimeChanged();
    void revisionChanged();
    void flowGoalPointsChanged();
    void flushed();

private slots:
    void onFlushTimerTick();

private:
    QVector<QPointF> m_pressurePoints;
    QVector<QPointF> m_flowPoints;
    QVector<QPointF> m_temperaturePoints;
    QVector<QPointF> m_flowGoalPoints;

    QPointer<FastLineRenderer> m_fastPressure;
    QPointer<FastLineRenderer> m_fastFlow;
    QPointer<FastLineRenderer> m_fastTemperature;

    qsizetype m_lastFlushedPressure = 0;
    qsizetype m_lastFlushedFlow = 0;
    qsizetype m_lastFlushedTemp = 0;

    bool m_flowGoalDirty = false;

    QTimer* m_flushTimer = nullptr;
    bool m_dirty = false;

    double m_maxTime = 5.0;
    double m_rawTime = 0.0;
    qint64 m_revision = 0;
    bool m_rawTimeDirty = false;

    void advanceRevision();

    static constexpr int FLUSH_INTERVAL_MS = 33;   // ~30fps chart updates
    static constexpr int INITIAL_CAPACITY = 600;    // Pre-allocate for 2min at 5Hz
    static constexpr double TRIM_SECONDS = 2.0;
};
