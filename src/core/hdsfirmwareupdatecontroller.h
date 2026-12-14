#pragma once

#include "hdsfirmwarecatalog.h"
#include "logcollapse.h"

#include <QObject>
#include <QPointer>
#include <QtQmlIntegration/qqmlintegration.h>

class QNetworkAccessManager;
class QNetworkReply;
class ScaleDevice;

// Once a start request is dispatched, the scale may refuse it two ways:
// synchronously and in-band (only WiFi has this reply channel — see
// ScaleDevice::firmwareUpdateRejected / updateError below), or asynchronously
// after accepting it, once it has checked its own signed catalog and closed its
// transport clients (openscale's pullOtaFail, shown only on the scale's own
// display). The second kind is a silent no-op here by construction; see
// isPreviewOrRcVersion() in hdsfirmwarecatalog.cpp for the case that puts a
// user in front of it.
class HdsFirmwareUpdateController : public QObject {
    Q_OBJECT

    QML_ELEMENT
    QML_UNCREATABLE("HdsFirmwareUpdateController is created in C++ and reached via MainController")

    Q_PROPERTY(bool checking READ checking NOTIFY checkingChanged)
    Q_PROPERTY(bool updateAvailable READ updateAvailable NOTIFY updateAvailableChanged)
    Q_PROPERTY(QString installedVersion READ installedVersion NOTIFY availabilityChanged)
    Q_PROPERTY(QString availableVersion READ availableVersion NOTIFY availabilityChanged)
    Q_PROPERTY(QString releaseNotes READ releaseNotes NOTIFY releaseNotesChanged)
    Q_PROPERTY(bool releaseNotesLoading READ releaseNotesLoading NOTIFY releaseNotesLoadingChanged)
    Q_PROPERTY(bool updateStarted READ updateStarted NOTIFY updateStartedChanged)
    Q_PROPERTY(QString updateError READ updateError NOTIFY updateErrorChanged)

public:
    explicit HdsFirmwareUpdateController(QNetworkAccessManager* networkManager, QObject* parent = nullptr);

    bool checking() const { return m_checking; }
    bool updateAvailable() const { return m_updateAvailable; }
    QString installedVersion() const;
    QString availableVersion() const;
    QString releaseNotes() const { return m_releaseNotes; }
    bool releaseNotesLoading() const { return m_releaseNotesLoading; }
    // True once a start request has been DISPATCHED, not accepted; it flips
    // back to false only on a synchronous refusal (see updateError). The scale
    // reports acceptance as QUEUED, never as installed, and no transport
    // carries progress, so never read this as a completed or confirmed update.
    bool updateStarted() const { return m_updateStarted; }
    // Non-empty when the scale explicitly, synchronously refused the request
    // (see ScaleDevice::firmwareUpdateRejected) — currently only reachable
    // over WiFi. Empty is not evidence of success on any transport.
    QString updateError() const { return m_updateError; }

    void setScaleDevice(ScaleDevice* scale);

public slots:
    void checkForUpdates();
    void loadReleaseNotes();
    void startUpdate();

signals:
    void checkingChanged();
    void updateAvailableChanged();
    void availabilityChanged();
    void releaseNotesChanged();
    void releaseNotesLoadingChanged();
    void updateStartedChanged();
    void updateErrorChanged();
    void activeScaleChanged();

private slots:
    void onFirmwareUpdateRejected(const QString& reason);

private:
    bool hdsConnected() const;
    void reportManifest(const QString& text, bool failure);
    void cancelReleaseNotesRequest();
    void reevaluateAvailability();
    void setUpdateAvailable(bool available);

    QNetworkAccessManager* m_network = nullptr;
    QPointer<ScaleDevice> m_scale;
    QPointer<QNetworkReply> m_manifestReply;
    QPointer<QNetworkReply> m_releaseNotesReply;
    std::optional<HdsFirmwareCatalog> m_catalog;
    std::optional<HdsFirmwareRelease> m_availableRelease;
    bool m_checking = false;
    bool m_updateAvailable = false;
    bool m_releaseNotesLoading = false;
    bool m_updateStarted = false;
    QString m_releaseNotes;
    QString m_updateError;
    QString m_shownInstalledVersion;
    LogCollapse m_manifestLog{LogCollapse::kChangesOnly};   // process lifetime: no flush
};
