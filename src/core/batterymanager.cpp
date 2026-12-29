#include "core/diagnosticlogging.h"
#include "batterymanager.h"
#include "settings.h"
#include "../ble/de1device.h"
#include <QDateTime>
#include <QDebug>

#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif

#ifdef Q_OS_IOS
#include <UIKit/UIKit.h>
#endif

namespace {
// The one rendering of the charging mode in the log; a raw enum read "mode= 1".
QString chargingModeLabel(bool usbChargerEnabled, int mode)
{
    static const char* modeNames[] = {"Off(always-on)", "On(55-65%)", "Night(90-95%)"};
    if (!usbChargerEnabled)
        return QStringLiteral("ChargerDisabled");
    return QLatin1String((mode >= 0 && mode <= 2) ? modeNames[mode] : "Unknown");
}
}  // namespace

// ─────────────────────────────────────────────────────────────────────────────
// Construction
// ─────────────────────────────────────────────────────────────────────────────

BatteryManager::BatteryManager(QObject* parent)
    : QObject(parent)
{
    // de1app's cadence; 10x inside the DE1's 10-minute port auto-enable.
    m_checkTimer.setInterval(60000);
    connect(&m_checkTimer, &QTimer::timeout, this, &BatteryManager::checkBattery);
    m_checkTimer.start();

    checkBattery();
}

// ─────────────────────────────────────────────────────────────────────────────
// Setup
// ─────────────────────────────────────────────────────────────────────────────

void BatteryManager::setAppActive(bool active) {
    if (m_appActive == active)
        return;
    m_appActive = active;
    // A silently gated poll is otherwise indistinguishable from a frozen event loop.
    DIAG_DEBUG(BATTERY, "BatteryManager") << "poll" << (active ? "re-armed (app no longer suspended)"
                                                  : "gated (app suspended)");
}

void BatteryManager::setDE1Device(DE1Device* device) {
    m_device = device;

    // Otherwise a reconnect after a BLE drop leaves the port in the wrong state for
    // up to a minute. While suspended this is gated (m_appActive); resume re-runs it.
    connect(device, &DE1Device::connectedChanged, this, [this]() {
        if (m_device && m_device->isConnected())
            checkBattery();
    });
}

void BatteryManager::setSettings(Settings* settings) {
    if (!settings) {
        DIAG_WARN(BATTERY, "BatteryManager") << "setSettings(nullptr) called — charging mode will use default (On/55-65%)";
        return;
    }
    m_settings = settings;
    m_chargingMode = m_settings->value("smartBatteryCharging", On).toInt();

    // Without it a restart at 60 % mid-drain would re-enable the port, and the 55 %
    // floor would never be reached.
    m_discharging = m_settings->value("battery/discharging", false).toBool();
    m_usbChargerEnabled = m_settings->value("battery/usbChargerEnabled", true).toBool();

    DIAG_DEBUG(BATTERY, "BatteryManager") << QStringLiteral("Loaded mode=%1 appCycle=%2 usbChargerEnabled=%3")
        .arg(chargingModeLabel(true, m_chargingMode),
             m_discharging ? QStringLiteral("drain") : QStringLiteral("charge"),
             m_usbChargerEnabled ? QStringLiteral("true") : QStringLiteral("false"));

    emit chargingModeChanged();
    emit usbChargerEnabledChanged();
}

// ─────────────────────────────────────────────────────────────────────────────
// Mode changes
// ─────────────────────────────────────────────────────────────────────────────

void BatteryManager::setChargingMode(int mode) {
    if (mode < Off || mode > Night) {
        DIAG_WARN(BATTERY, "BatteryManager") << "setChargingMode() called with invalid value" << mode << "— ignoring";
        return;
    }

    if (m_chargingMode == mode)
        return;

    m_chargingMode = mode;
    DIAG_DEBUG(BATTERY, "BatteryManager") << "Charging mode set to" << mode;

    // A count from the previous mode could cause a spurious resolved emission.
    m_chargingMismatchCount = 0;
    if (m_chargingMismatch) {
        m_chargingMismatch = false;
        emit chargingMismatchResolved();
    }

    if (m_settings)
        m_settings->setValue("smartBatteryCharging", mode);

    emit chargingModeChanged();

    checkBattery();
}

void BatteryManager::setUsbChargerEnabled(bool enabled) {
    if (m_usbChargerEnabled == enabled)
        return;

    m_usbChargerEnabled = enabled;
    DIAG_INFO(BATTERY, "BatteryManager") << "USB charger" << (enabled ? "enabled" : "disabled") << "by user";

    m_chargingMismatchCount = 0;
    if (m_chargingMismatch) {
        m_chargingMismatch = false;
        emit chargingMismatchResolved();
    }

    if (m_settings)
        m_settings->setValue("battery/usbChargerEnabled", enabled);

    emit usbChargerEnabledChanged();
    checkBattery();
}

// ─────────────────────────────────────────────────────────────────────────────
// Battery reading
// ─────────────────────────────────────────────────────────────────────────────

void BatteryManager::checkBattery() {
    // See m_appActive.
    if (!m_appActive)
        return;

    const int previousPercent = measuredPercent();
    const int previousCharging = measuredCharging();
    m_measuredPercent = -1;
    const int newPercent = readPlatformBatteryPercent();
    if (previousPercent != measuredPercent() || previousCharging != measuredCharging())
        emit measurementsChanged();

    if (newPercent != m_batteryPercent) {
        m_batteryPercent = newPercent;
        emit batteryPercentChanged();
    }

    applySmartCharging();
}

int BatteryManager::readPlatformBatteryPercent() {
#ifdef Q_OS_ANDROID
    // ACTION_BATTERY_CHANGED is a sticky broadcast — registering a null receiver
    // returns the most recent cached intent without needing a persistent receiver.
    QJniObject context = QJniObject::callStaticObjectMethod(
        "org/qtproject/qt/android/QtNative",
        "getContext",
        "()Landroid/content/Context;");

    if (!context.isValid()) {
        DIAG_WARN(BATTERY, "BatteryManager") << "QtNative.getContext() returned null — JNI context unavailable, battery reading skipped";
        return 100;
    }

    QJniObject intentFilter("android/content/IntentFilter",
        "(Ljava/lang/String;)V",
        QJniObject::fromString("android.intent.action.BATTERY_CHANGED").object<jstring>());

    QJniObject intent = context.callObjectMethod(
        "registerReceiver",
        "(Landroid/content/BroadcastReceiver;Landroid/content/IntentFilter;)Landroid/content/Intent;",
        nullptr,
        intentFilter.object());

    if (!intent.isValid()) {
        DIAG_WARN(BATTERY, "BatteryManager") << "registerReceiver() returned null intent — battery status unavailable";
        return 100;
    }

    jint level = intent.callMethod<jint>("getIntExtra",
        "(Ljava/lang/String;I)I",
        QJniObject::fromString("level").object<jstring>(), -1);

    jint scale = intent.callMethod<jint>("getIntExtra",
        "(Ljava/lang/String;I)I",
        QJniObject::fromString("scale").object<jstring>(), 100);

    if (level < 0 || scale <= 0)
        return 100;

    // DISCHARGING here means the DE1's USB port is electrically off, even with the
    // cable plugged in.
    m_androidBatteryStatus = intent.callMethod<jint>("getIntExtra",
        "(Ljava/lang/String;I)I",
        QJniObject::fromString("status").object<jstring>(), -1);

    // UNPLUGGED: the port gives no voltage — our command, the DE1 asleep, or the
    // cable removed.
    m_androidPlugged = intent.callMethod<jint>("getIntExtra",
        "(Ljava/lang/String;I)I",
        QJniObject::fromString("plugged").object<jstring>(), -1);

    m_measuredPercent = (level * 100) / scale;
    return m_measuredPercent;

#elif defined(Q_OS_IOS)
    [[UIDevice currentDevice] setBatteryMonitoringEnabled:YES];
    float level = [[UIDevice currentDevice] batteryLevel];
    if (level < 0)
        return 100;  // level unknown

    UIDeviceBatteryState iosState = [[UIDevice currentDevice] batteryState];
    switch (iosState) {
    case UIDeviceBatteryStateCharging:
        m_androidBatteryStatus = 2;  // CHARGING
        m_androidPlugged = 2;        // USB (best guess — iOS doesn't distinguish source)
        break;
    case UIDeviceBatteryStateFull:
        m_androidBatteryStatus = 5;  // FULL
        m_androidPlugged = 2;        // USB
        break;
    case UIDeviceBatteryStateUnplugged:
        m_androidBatteryStatus = 3;  // DISCHARGING
        m_androidPlugged = 0;        // UNPLUGGED
        break;
    default:  // UIDeviceBatteryStateUnknown
        m_androidBatteryStatus = 1;  // UNKNOWN
        m_androidPlugged = -1;
        break;
    }

    m_measuredPercent = static_cast<int>(level * 100);
    return m_measuredPercent;

#else
    return 100;  // Desktop — no real battery
#endif
}

// ─────────────────────────────────────────────────────────────────────────────
// Smart charging logic
// ─────────────────────────────────────────────────────────────────────────────

void BatteryManager::applySmartCharging() {
    // Disconnected: the DE1 auto-enables its port after 10 minutes anyway.
    if (!m_device || !m_device->isConnected()) {
        if (!m_device) {
            DIAG_DEBUG(BATTERY, "BatteryManager") << "DE1 device not yet set, skipping charger command";
        } else {
            // Same key as the poll line: once a minute while the DE1 is away, the
            // first says it and the poll line that follows reconnect carries the tally.
            const QString skipped = QStringLiteral("mode=%1 — DE1 not connected, skipping charger command")
                .arg(chargingModeLabel(m_usbChargerEnabled, m_chargingMode));
            LogCollapse::Collapsed collapsed;
            if (m_pollCollapse.shouldLog(QStringLiteral("poll"), skipped,
                                        QDateTime::currentMSecsSinceEpoch(), &collapsed)) {
                DIAG_DEBUG(BATTERY, "BatteryManager") << QStringLiteral("battery=%1% %2")
                    .arg(m_batteryPercent).arg(skipped) + m_pollCollapse.suffixSimilar(collapsed);
            }
        }
        return;
    }

    // ── Step 1: decide whether the DE1 USB port should be on ─────────────────

    bool shouldChargerBeOn = true;

    if (!m_usbChargerEnabled) {
        // Port off regardless of mode; m_discharging is left alone so the mode's
        // cycle resumes where it was when the charger is switched back on.
        shouldChargerBeOn = false;
    } else switch (m_chargingMode) {

    case Off:
        shouldChargerBeOn = true;
        break;

    case On:
        if (m_discharging) {
            if (m_batteryPercent <= 55) {
                shouldChargerBeOn = true;
                m_discharging = false;
                if (m_settings) m_settings->setValue("battery/discharging", false);
                DIAG_INFO(BATTERY, "BatteryManager") << QStringLiteral("Battery at %1%, requesting charge enable").arg(m_batteryPercent);
            } else {
                shouldChargerBeOn = false;
            }
        } else {
            if (m_batteryPercent >= 65) {
                shouldChargerBeOn = false;
                m_discharging = true;
                if (m_settings) m_settings->setValue("battery/discharging", true);
                DIAG_INFO(BATTERY, "BatteryManager") << QStringLiteral("Battery at %1%, requesting charge disable").arg(m_batteryPercent);
            } else {
                shouldChargerBeOn = true;
            }
        }
        break;

    case Night:
        if (m_discharging) {
            if (m_batteryPercent <= 90) {
                shouldChargerBeOn = true;
                m_discharging = false;
                if (m_settings) m_settings->setValue("battery/discharging", false);
                DIAG_INFO(BATTERY, "BatteryManager") << QStringLiteral("Night mode - battery at %1%, requesting charge enable").arg(m_batteryPercent);
            } else {
                shouldChargerBeOn = false;
            }
        } else {
            if (m_batteryPercent >= 95) {
                shouldChargerBeOn = false;
                m_discharging = true;
                if (m_settings) m_settings->setValue("battery/discharging", true);
                DIAG_INFO(BATTERY, "BatteryManager") << QStringLiteral("Night mode - battery at %1%, requesting charge disable").arg(m_batteryPercent);
            } else {
                shouldChargerBeOn = true;
            }
        }
        break;

    default:
        DIAG_WARN(BATTERY, "BatteryManager") << "Unknown charging mode" << m_chargingMode
                   << "— defaulting to always-on. Check QSettings for corruption.";
        shouldChargerBeOn = true;
        break;
    }

    // ── Step 2: log state changes ─────────────────────────────────────────────

    const QString modeName = chargingModeLabel(m_usbChargerEnabled, m_chargingMode);

    const char* osStatus = "n/a";
    switch (m_androidBatteryStatus) {
    case 1: osStatus = "UNKNOWN";      break;
    case 2: osStatus = "CHARGING";     break;
    case 3: osStatus = "DISCHARGING";  break;
    case 4: osStatus = "NOT-CHARGING"; break;
    case 5: osStatus = "FULL";         break;
    }

    // On iOS, USB just means "some wired source" — iOS can't distinguish DE1 from wall.
    const char* osPlugged = "n/a";
    switch (m_androidPlugged) {
    case 0: osPlugged = "UNPLUGGED"; break;
    case 1: osPlugged = "AC";        break;
#ifdef Q_OS_IOS
    case 2: osPlugged = "USB";       break;
#else
    case 2: osPlugged = "USB(DE1)";  break;
#endif
    case 4: osPlugged = "WIRELESS";  break;
    }

    // Progress in five-point steps, so the battery curve can be reconstructed;
    // one-percent movement would defeat changes-only suppression.
    const QString state = QStringLiteral("mode=%1 requestedCharger=%2 appCycle=%3 status=%4 plugged=%5")
        .arg(modeName, shouldChargerBeOn ? QStringLiteral("ON") : QStringLiteral("OFF"))
        // The app's half of the charge window, not the battery's state: that is status=.
        .arg(m_discharging ? QStringLiteral("drain") : QStringLiteral("charge"))
        .arg(osStatus, osPlugged);
    if (state != m_lastLoggedBatteryState || m_lastLoggedBatteryPercent < 0
        || qAbs(m_batteryPercent - m_lastLoggedBatteryPercent) >= 5)
        m_lastLoggedBatteryPercent = m_batteryPercent;
    const QString gate = state + QStringLiteral(" progress=%1").arg(m_lastLoggedBatteryPercent);
    LogCollapse::Collapsed collapsed;
    if (m_pollCollapse.shouldLog(QStringLiteral("poll"), gate,
                                QDateTime::currentMSecsSinceEpoch(), &collapsed)) {
        m_lastLoggedBatteryState = state;
        DIAG_DEBUG(BATTERY, "BatteryManager") << QStringLiteral("battery=%1% %2")
            .arg(m_batteryPercent).arg(state) + m_pollCollapse.suffixSimilar(collapsed);
    }

    // ── Step 3: send the command to the DE1 ──────────────────────────────────
    //
    // force=true: port-OFF must be reasserted every cycle or the DE1's 10-minute
    // auto-enable overrides it.
    //
    // The OS sample step 5 judges was read at the top of this pass, so it reflects
    // the PREVIOUS command, not this one.
    const bool sampleTakenUnderOnCommand = m_portCommandedOn;
    m_device->setUsbChargerOn(shouldChargerBeOn, true);
    m_portCommandedOn = shouldChargerBeOn;

    // ── Step 4: update isCharging to reflect reality, not just our intent ────
    //
    // Not shouldChargerBeOn: the UI would show "Charging" while the port delivered
    // no power and the battery drained.
    bool actuallyCharging = (m_androidBatteryStatus != -1)
        ? osReportsCharging()
        : shouldChargerBeOn;

    if (m_isCharging != actuallyCharging) {
        m_isCharging = actuallyCharging;
        emit isChargingChanged();
    }

    // ── Step 5: mismatch detection ───────────────────────────────────────────
    //
    // Causes: the DE1 asleep (most common overnight), the DE1 briefly cutting USB
    // power for its heater, a silently failed BLE write, or the cable removed. The
    // threshold counts observations, not measured outage duration.
    if (m_androidBatteryStatus != -1) {
        // m_androidPlugged as a second signal catches NOT_CHARGING(4) with the cable
        // connected; iOS cannot report NOT_CHARGING, so it misses that case.
        const bool osDischarging = (m_androidBatteryStatus == 3);
        const bool portActuallyOff = osDischarging || (m_androidPlugged == 0);

        constexpr int kMismatchAlertThreshold = 5;  // consecutive samples, including resume checks

        // A sample read while the port was deliberately off is not evidence against
        // an ON command sent after it, or the drain -> charge flip counts a false mismatch.
        if (shouldChargerBeOn && portActuallyOff && sampleTakenUnderOnCommand) {
            m_chargingMismatchCount++;

            m_device->setUsbChargerOn(true, true);

            if (m_chargingMismatchCount < kMismatchAlertThreshold) {
                // DEBUG, not WARN: below the threshold this has not yet gone wrong,
                // and a WARN here would sit above the DEBUG line that resolves it.
                // The escalation below is the event worth a WARN.
                //
                // A "cycle 1 of 5" every ~2.5 h, never reaching 2, is the drain ->
                // charge flip pass, excluded by sampleTakenUnderOnCommand (SM-X210
                // log, 2026-10-25).
                DIAG_DEBUG(BATTERY, "BatteryManager") << "desiredChargerOn=true; pre-command OS sample indicates discharge/unplugged"
                         << "(battery=" << m_batteryPercent << "%, cycle"
                         << m_chargingMismatchCount << "of" << kMismatchAlertThreshold
                         << "). Retrying; not yet reported as a fault.";
            } else {
                DIAG_WARN(BATTERY, "BatteryManager") << "ALERT - requested charging disagrees with OS samples; consecutiveSamples="
                           << m_chargingMismatchCount << "battery=" << m_batteryPercent << "%";
                if (!m_chargingMismatch) {
                    m_chargingMismatch = true;
                    emit chargingMismatchDetected();
                }
            }
        } else {
            if (m_chargingMismatch) {
                // INFO by audience: a resolution is not a problem, so not WARN, but
                // it must reach the connections view that showed the fault. A reader
                // filtered to WARN sees the ALERT above stop repeating instead.
                DIAG_INFO(BATTERY, "BatteryManager") << "Charging mismatch alert cleared; priorMismatchedSamples="
                        << m_chargingMismatchCount << "desiredChargerOn=" << shouldChargerBeOn;
                m_chargingMismatch = false;
                emit chargingMismatchResolved();
            } else if (m_chargingMismatchCount > 0) {
                DIAG_DEBUG(BATTERY, "BatteryManager") << "OS sample and desired charging now agree; priorMismatchedSamples="
                         << m_chargingMismatchCount << "(no alert shown; duration of any physical interruption unknown)";
            }
            m_chargingMismatchCount = 0;
        }
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// App lifecycle safety
// ─────────────────────────────────────────────────────────────────────────────

void BatteryManager::ensureChargerOn() {
    // Otherwise a port smart charging turned off stays off for up to 10 minutes
    // after exit. Matches de1app's app_exit.
    if (!m_usbChargerEnabled)
        return;
    if (m_device && m_device->isConnected()) {
        DIAG_DEBUG(BATTERY, "BatteryManager") << "Ensuring charger is ON (app exit/suspend safety)";
        // Urgent, meaning FRONT of the shared GATT queue rather than behind whatever
        // else is waiting. Not a bypass: it still waits for any operation already
        // outstanding, on this device or another. See DE1Transport::writeUrgent and
        // the iOS-suspend note at the caller in main.cpp for why one event-loop turn
        // is available here.
        m_device->setUsbChargerOnUrgent(true);
        m_portCommandedOn = true;
    }
}
