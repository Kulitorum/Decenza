#pragma once

#include "machinefeature.h"

class SettingsAutoWake;

// Keeps Auto-Wake and Auto-Sleep on a machine with a clock of its own, so they work while the
// tablet is off. The settings stay the only place to edit them.
class WakeSchedule final
    : public ReportedMachineFeature<WakeScheduleFeature, WakeScheduleState, &MachineModel::wakeSchedule> {
public:
    WakeSchedule(DE1Device* machine, const SettingsAutoWake& settings, QObject* parent = nullptr);

    // Every enabled day, for as long as the app would keep the machine awake.
    static QList<WakePeriod> periods(const SettingsAutoWake& settings);
    // As "Mon 07:00-09:00, ...".
    static QString inWords(const QList<WakePeriod>& periods);

protected:
    QString describe() const override;
    void onTaken(uint32_t address) override;
    void onAllRead() override { store(); }
    void forget() override;

private:
    void store();
    void beforeSleep();

    const SettingsAutoWake& m_settings;
    bool m_clockSent = false;
    bool m_stored = false;  // and read back
};
