#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QQuickItem>
#include <QStringList>
#include <QtQmlIntegration/qqmlintegration.h>

class QQuickItemView;

// Diagnostic for #2253: on Android the grind wheel can jump ~200 rows the instant a
// drag starts. Records the wheel ListView's public state, Flickable's private drag
// bounds and the pointer events reaching it. When the selected row moves 5+ rows in
// one step outside a programmatic snap, logs those records and the stack that moved it.
// Remove once #2253 is understood.
class WheelJumpProbe : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString label READ label WRITE setLabel NOTIFY labelChanged FINAL)

public:
    explicit WheelJumpProbe(QObject* parent = nullptr);

    QString label() const { return m_label; }
    void setLabel(const QString& label);

    // The Tumbler's internal ListView. Re-attaching the same view only rebases.
    Q_INVOKABLE void attach(QQuickItem* view);
    // Bracket a programmatic reposition so its jump is not reported.
    Q_INVOKABLE void beginSnap();
    Q_INVOKABLE void endSnap();

signals:
    void labelChanged();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void record(const QString& what);
    void onCurrentIndexChanged();
    void onCountChanged();
    void report(const QString& reason);
    QString state() const;

    static constexpr int kJumpRows = 5;
    static constexpr int kRingSize = 40;
    static constexpr int kMaxReports = 3;

    QPointer<QQuickItemView> m_view;
    QString m_label;
    QElapsedTimer m_clock;
    QStringList m_ring;
    int m_lastIndex = -1;
    int m_snapDepth = 0;
    int m_reports = 0;
};
