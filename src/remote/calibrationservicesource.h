#pragma once

#include "rep_calibrationservice_source.h"
#include "serviceoperation.h"

class DE1Device;
class MachineState;
class ProfileManager;
class Settings;
class SteamHealthTracker;

class NativeCalibrationSource final : public CalibrationStateSimpleSource
{
    Q_OBJECT
public:
    NativeCalibrationSource(Settings& settings, ProfileManager& profiles,
                            MachineState& machineState, DE1Device& device,
                            SteamHealthTracker& steamHealth, QObject* parent = nullptr);

    void refresh() override;
    void execute(QString requestId, QString operation, QVariantMap arguments,
                 qint64 expectedRevision) override;

private:
    void publish(bool changed = false);
    void hostChanged();
    void finish(const QString& requestId, const QString& operation, bool success,
                const QVariantMap& result = {}, const QString& reason = {});
    QVariantMap capture() const;

    Settings& m_settings;
    ProfileManager& m_profiles;
    MachineState& m_machineState;
    DE1Device& m_device;
    SteamHealthTracker& m_steamHealth;
    ServiceRequestIds m_requests;
    qint64 m_revision = 0;
    bool m_applyingOperation = false;
    bool m_hostChangedDuringOperation = false;
};
