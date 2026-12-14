#ifndef CRASHREPORTER_H
#define CRASHREPORTER_H

#include <QObject>
#include <QNetworkAccessManager>
#include <QString>
#include <QStringList>

/**
 * @brief Sends crash reports to api.decenza.coffee which creates GitHub issues.
 */
class CrashReporter : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool submitting READ isSubmitting NOTIFY submittingChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

    // What the PREVIOUS run left behind, read by CrashHandler at startup and handed here by
    // main(); CrashReportDialog passes them back to submitReport(). CONSTANT because they describe
    // a run that has ended. Clearing the log is MainController::clearCrashLog(), which deletes
    // CrashHandler's file and writes nothing back here.
    Q_PROPERTY(QString previousCrashLog READ previousCrashLog CONSTANT)
    Q_PROPERTY(QString previousDebugLogTail READ previousDebugLogTail CONSTANT)

public:
    explicit CrashReporter(QObject* parent = nullptr);

    bool isSubmitting() const { return m_submitting; }
    QString lastError() const { return m_lastError; }

    QString previousCrashLog() const { return m_previousCrashLog; }
    QString previousDebugLogTail() const { return m_previousDebugLogTail; }

    /// Called once by main() before the QML engine loads. Not a QML setter: the properties are
    /// CONSTANT, so a later change would not notify anything that already read them.
    void setPreviousRun(const QString& crashLog, const QString& debugLogTail)
    {
        m_previousCrashLog = crashLog;
        m_previousDebugLogTail = debugLogTail;
    }

    /// Emits submitted() or failed() when done.
    Q_INVOKABLE void submitReport(const QString& crashLog,
                                   const QString& userNotes = QString(),
                                   const QString& debugLogTail = QString());

    /// android, ios, windows, macos or linux
    Q_INVOKABLE QString platform() const;

    Q_INVOKABLE QString deviceInfo() const;

    /// Page stack (objectNames, bottom to top) for the next crash report's header.
    Q_INVOKABLE void setPageStack(const QStringList& pages) const;

    /// Called from main.cpp before an Android APK install dispatches so no
    /// QSocketNotifier survives into the install handover (#865).
    void clearConnectionCache() { m_networkManager.clearConnectionCache(); }

signals:
    void submittingChanged();
    void lastErrorChanged();
    void submitted(const QString& issueUrl);
    void failed(const QString& error);

private slots:
    void onReplyFinished();

private:
    QNetworkAccessManager m_networkManager;
    bool m_submitting = false;
    QString m_lastError;
    QString m_previousCrashLog;
    QString m_previousDebugLogTail;

    void setSubmitting(bool submitting);
    void setLastError(const QString& error);
};

#endif // CRASHREPORTER_H
