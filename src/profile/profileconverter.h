#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <QtQmlIntegration/qqmlintegration.h>
// Batch-converts de1app .tcl profiles to Decenza's JSON format.
class ProfileConverter : public QObject {
    Q_OBJECT

    QML_ELEMENT
    QML_UNCREATABLE("ProfileConverter is created in C++ and reached via MainController")

    Q_PROPERTY(bool isConverting READ isConverting NOTIFY isConvertingChanged)
    Q_PROPERTY(int totalFiles READ totalFiles NOTIFY progressChanged)
    Q_PROPERTY(int processedFiles READ processedFiles NOTIFY progressChanged)
    Q_PROPERTY(int successCount READ successCount NOTIFY progressChanged)
    Q_PROPERTY(int errorCount READ errorCount NOTIFY progressChanged)
    Q_PROPERTY(int skippedCount READ skippedCount NOTIFY progressChanged)
    Q_PROPERTY(QString currentFile READ currentFile NOTIFY currentFileChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusMessageChanged)

public:
    explicit ProfileConverter(QObject* parent = nullptr);

    bool isConverting() const { return m_converting; }
    int totalFiles() const { return m_totalFiles; }
    int processedFiles() const { return m_processedFiles; }
    int successCount() const { return m_successCount; }
    int errorCount() const { return m_errorCount; }
    int skippedCount() const { return m_skippedCount; }
    QString currentFile() const { return m_currentFile; }
    QString statusMessage() const { return m_statusMessage; }

    // False if already running or the paths are invalid.
    Q_INVOKABLE bool convertProfiles(const QString& sourceDir, const QString& destDir, bool overwriteExisting = false);

    // Host-service entry point: bundleRoot must be a fresh, private temp directory.
    // The method creates profiles/ and resources.qrc there, then reuses the
    // canonical parser/conversion pipeline without exposing QML-selected paths.
    bool convertProfilesToBundle(const QString& sourceDir, const QString& bundleRoot,
                                 bool overwriteExisting = false);

    Q_INVOKABLE QStringList errors() const { return m_errors; }

signals:
    void isConvertingChanged();
    void progressChanged();
    void currentFileChanged();
    void statusMessageChanged();
    void conversionComplete(int success, int errors);
    void conversionError(const QString& message);

private slots:
    void onProcessNextFile();

private:
    void setStatus(const QString& message);
    QString generateFilename(const QString& title) const;
    void updateResourcesQrc();

    bool m_converting = false;
    int m_totalFiles = 0;
    int m_processedFiles = 0;
    int m_successCount = 0;
    int m_errorCount = 0;
    int m_skippedCount = 0;
    QString m_currentFile;
    QString m_statusMessage;
    QStringList m_errors;

    QStringList m_pendingFiles;
    QString m_destDir;
    bool m_overwriteExisting = false;
};
