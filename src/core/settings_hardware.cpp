#include "settings_hardware.h"
#include "settings.h"
#include "ai/portaltailanalyzer.h"

// For the [Bluetooth][ConnectionPriority] marker on the two persist-failure warnings
// below: a blemanager.cpp line tells the reader to look for a "Failed to PERSIST"
// warning next, so both must answer the same grep.
#include "../ble/bluetoothlogging.h"

#include <QtGlobal>
#include <QDebug>

namespace {
constexpr auto portalAddressKey = "portal/address";
constexpr auto portalNameKey = "portal/name";
constexpr auto portalSyncDisplayKey = "portal/syncDisplay";
constexpr auto portalMountingModeKey = "portal/mountingMode";

QString normalizePortalMountingMode(const QString& mode)
{
    const auto decoded = PortalTailAnalyzer::mountingModeFromString(mode, Qt::CaseInsensitive);
    return PortalTailAnalyzer::mountingModeToString(decoded == PortalTailAnalyzer::MountingMode::Unknown
        ? PortalTailAnalyzer::MountingMode::OnScale : decoded);
}
}

QString SettingsHardware::portalAddress() const { return m_settings.value(portalAddressKey).toString(); }
QString SettingsHardware::portalName() const { return m_settings.value(portalNameKey).toString(); }
bool SettingsHardware::portalSyncDisplay() const { return m_settings.value(portalSyncDisplayKey, true).toBool(); }
QString SettingsHardware::portalMountingMode() const
{
    return normalizePortalMountingMode(m_settings.value(portalMountingModeKey).toString());
}

void SettingsHardware::setPortalDevice(const QString& address, const QString& name)
{
    if (portalAddress() == address && portalName() == name) return;
    m_settings.setValue(portalAddressKey, address);
    m_settings.setValue(portalNameKey, name);
    emit portalDeviceChanged();
}

void SettingsHardware::setPortalSyncDisplay(bool enabled)
{
    if (portalSyncDisplay() == enabled) return;
    m_settings.setValue(portalSyncDisplayKey, enabled);
    emit portalSyncDisplayChanged();
}

void SettingsHardware::setPortalMountingMode(const QString& mode)
{
    const QString normalized = normalizePortalMountingMode(mode);
    if (portalMountingMode() == normalized) return;
    m_settings.setValue(portalMountingModeKey, normalized);
    emit portalMountingModeChanged();
}

SettingsHardware::SettingsHardware(QObject* parent)
    : QObject(parent)
{
}

int SettingsHardware::heaterIdleTemp() const {
    int val = m_settings.value("calibration/heaterIdleTemp", 990).toInt();
    return qBound(0, val, 990);
}

void SettingsHardware::setHeaterIdleTemp(int value) {
    if (heaterIdleTemp() != value) {
        m_settings.setValue("calibration/heaterIdleTemp", value);
        emit heaterIdleTempChanged();
    }
}

int SettingsHardware::heaterWarmupFlow() const {
    int val = m_settings.value("calibration/heaterWarmupFlow", 20).toInt();
    return qBound(5, val, 60);
}

void SettingsHardware::setHeaterWarmupFlow(int value) {
    if (heaterWarmupFlow() != value) {
        m_settings.setValue("calibration/heaterWarmupFlow", value);
        emit heaterWarmupFlowChanged();
    }
}

int SettingsHardware::heaterTestFlow() const {
    int val = m_settings.value("calibration/heaterTestFlow", 40).toInt();
    return qBound(5, val, 80);
}

void SettingsHardware::setHeaterTestFlow(int value) {
    if (heaterTestFlow() != value) {
        m_settings.setValue("calibration/heaterTestFlow", value);
        emit heaterTestFlowChanged();
    }
}

int SettingsHardware::heaterWarmupTimeout() const {
    int val = m_settings.value("calibration/heaterWarmupTimeout", 10).toInt();
    return qBound(10, val, 300);
}

void SettingsHardware::setHeaterWarmupTimeout(int value) {
    if (heaterWarmupTimeout() != value) {
        m_settings.setValue("calibration/heaterWarmupTimeout", value);
        emit heaterWarmupTimeoutChanged();
    }
}

int SettingsHardware::hotWaterFlowRate() const {
    int val = m_settings.value("calibration/hotWaterFlowRate", 10).toInt();
    return qBound(5, val, 100);
}

void SettingsHardware::setHotWaterFlowRate(int value) {
    if (hotWaterFlowRate() != value) {
        m_settings.setValue("calibration/hotWaterFlowRate", value);
        emit hotWaterFlowRateChanged();
    }
}

bool SettingsHardware::steamTwoTapStop() const {
    return m_settings.value("calibration/steamTwoTapStop", false).toBool();
}

void SettingsHardware::setSteamTwoTapStop(bool value) {
    if (steamTwoTapStop() != value) {
        m_settings.setValue("calibration/steamTwoTapStop", value);
        emit steamTwoTapStopChanged();
    }
}

int SettingsHardware::shotsSinceCleaning() const {
    return m_settings.value("maintenance/shotsSinceCleaning", 0).toInt();
}

void SettingsHardware::setShotsSinceCleaning(int value) {
    value = qMax(0, value);
    if (shotsSinceCleaning() != value) {
        m_settings.setValue("maintenance/shotsSinceCleaning", value);
        emit shotsSinceCleaningChanged();
    }
}

int SettingsHardware::backflushReminderShots() const {
    return m_settings.value("maintenance/backflushReminderShots", 80).toInt();
}

void SettingsHardware::setBackflushReminderShots(int value) {
    value = qBound(0, value, MaxBackflushReminderShots);
    if (backflushReminderShots() != value) {
        m_settings.setValue("maintenance/backflushReminderShots", value);
        emit backflushReminderShotsChanged();
    }
}

int SettingsHardware::fanThreshold() const {
    int val = m_settings.value("calibration/fanThreshold", 60).toInt();
    return qBound(0, val, 60);
}

void SettingsHardware::setFanThreshold(int value) {
    value = qBound(0, value, 60);
    if (fanThreshold() != value) {
        m_settings.setValue("calibration/fanThreshold", value);
        emit fanThresholdChanged();
    }
}

// --- Connection-priority weak-device classification (D9) ---

bool SettingsHardware::cpLatched() const {
    return m_settings.value("connectionPriority/latched", false).toBool();
}

QString SettingsHardware::cpTriggerKind() const {
    return m_settings.value("connectionPriority/triggerKind").toString();
}

QString SettingsHardware::cpSetTimeIso() const {
    return m_settings.value("connectionPriority/setTimeIso").toString();
}

int SettingsHardware::cpBuildCode() const {
    return m_settings.value("connectionPriority/buildCode", 0).toInt();
}

int SettingsHardware::cpEpoch() const {
    return m_settings.value("connectionPriority/detectionEpoch", -1).toInt();
}

void SettingsHardware::setConnectionPriorityLatch(const QString& triggerKind,
                                                  const QString& setTimeIso,
                                                  int buildCode,
                                                  int detectionEpoch) {
    m_settings.setValue("connectionPriority/latched", true);
    m_settings.setValue("connectionPriority/triggerKind", triggerKind);
    m_settings.setValue("connectionPriority/setTimeIso", setTimeIso);
    m_settings.setValue("connectionPriority/buildCode", buildCode);
    m_settings.setValue("connectionPriority/detectionEpoch", detectionEpoch);
    // setValue() drops a write silently on read-only storage or a full disk, and the
    // classification would then re-detect every run with no log trail.
    m_settings.sync();
    if (m_settings.status() != QSettings::NoError) {
        BT_WARN_TAGGED("ConnectionPriority",
            QStringLiteral("Failed to PERSIST connection-priority classification "
               "(QSettings status %1) — it is in-memory-only this run; the device "
               "will re-detect on the next restart instead of starting at BALANCED")
                .arg(static_cast<int>(m_settings.status())));
    }
}

void SettingsHardware::clearConnectionPriorityLatch() {
    // Remove ONLY the latch sub-keys, NOT the whole "connectionPriority" group:
    // the sibling connectionPriority/policyMode is an operator choice that must
    // survive a latch clear (MCP reset / epoch re-detect). Each absent key
    // defaults correctly (cpLatched() ⇒ false, cpEpoch() ⇒ -1, etc.).
    m_settings.remove("connectionPriority/latched");
    m_settings.remove("connectionPriority/triggerKind");
    m_settings.remove("connectionPriority/setTimeIso");
    m_settings.remove("connectionPriority/buildCode");
    m_settings.remove("connectionPriority/detectionEpoch");
}

QString SettingsHardware::cpMode() const {
    return m_settings.value("connectionPriority/policyMode").toString();
}

void SettingsHardware::setCpMode(const QString& mode) {
    m_settings.setValue("connectionPriority/policyMode", mode);
    // As in setConnectionPriorityLatch(): a silently dropped write would look
    // like "mode keeps reverting to enforce" with no trail.
    m_settings.sync();
    if (m_settings.status() != QSettings::NoError) {
        BT_WARN_TAGGED("ConnectionPriority",
            QStringLiteral("Failed to PERSIST connection-priority policy mode "
               "(QSettings status %1) — mode change is in-memory-only this run")
                .arg(static_cast<int>(m_settings.status())));
    }
}
