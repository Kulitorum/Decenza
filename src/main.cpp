#include "remote/bagservice.h"
#include "remote/bagservicesource.h"
#include "remote/profileservice.h"
#include "remote/calibrationservice.h"
#include "remote/calibrationservicesource.h"
#include "remote/flowcalibrationservice.h"
#include "remote/flowcalibrationservicesource.h"
#include "remote/sensorcalibrationservice.h"
#include "remote/sensorcalibrationservicesource.h"
#include "remote/historyservice.h"
#include "remote/screensaverservice.h"
#include "remote/screensaverservicesource.h"
#include "remote/libraryservice.h"
#include "remote/libraryservicesource.h"
#include "remote/thememanagementservice.h"
#include "remote/thememanagementservicesource.h"
#include "remote/layoutservice.h"
#include "remote/layoutservicesource.h"
#include "remote/settingspreferencesservice.h"
#include "remote/settingspreferencesservicesource.h"
#include "remote/comparisonservice.h"
#include "remote/comparisonservicesource.h"
#include "remote/conversationsession.h"
#include "remote/conversationsessionsource.h"
#include <QUuid>
#include <QQmlComponent>
#include "remote/historyservicesource.h"
#include "remote/shotreviewactions.h"
#include "remote/shotreviewactionssource.h"
#include "remote/profileservicesource.h"
#include "remote/recipecontextservice.h"
#include "remote/recipecontextservicesource.h"
#include "remote/beanuiservice.h"
#include "remote/beanuiservicesource.h"
#include "remote/beansearchservice.h"
#include "remote/beansearchservicesource.h"
#include "remote/hoststatusservice.h"
#include "remote/hoststatusservicesource.h"
#include "remote/preparationservice.h"
#include "remote/preparationservicesource.h"
#include "remote/hostsessionservice.h"
#include "remote/hostsessionservicesource.h"
#include "remote/machinecontrolservice.h"
#include "remote/machinecontrolservicesource.h"
#include "remote/liveshotgraphservice.h"
#include "remote/liveshotgraphservicesource.h"
#include "remote/steamservice.h"
#include "remote/steamservicesource.h"
#include "remote/equipmentservice.h"
#include "remote/recipeservice.h"
#include "remote/recipeservicesource.h"
#include "remote/equipmentservicesource.h"
#include "remote/maintenanceservice.h"
#include "remote/maintenanceservicesource.h"
#include "remote/mqttservice.h"
#include "remote/mqttservicesource.h"
#include "remote/backupservice.h"
#include "remote/backupservicesource.h"
#include "core/keyboard.h"
#include "core/fullbackuprestore.h"
#include "remote/datamigrationservice.h"
#include "remote/datamigrationservicesource.h"
#include "remote/importservice.h"
#include "remote/importservicesource.h"
#include "remote/debugconversionservice.h"
#include "remote/debugconversionservicesource.h"
#include "remote/globalsupportservice.h"
#include "remote/globalsupportservicesource.h"
#include "remote/shotserversettingsservice.h"
#include "remote/shotserversettingsservicesource.h"
#include "remote/profileimportservice.h"
#include "remote/profileimportservicesource.h"
#include "remote/visualizerprofileimportservice.h"
#include "remote/visualizerprofileimportservicesource.h"
#include "remote/aisettingsservice.h"
#include "remote/aisettingsservicesource.h"
#include "remote/updateservice.h"
#include "remote/updateservicesource.h"
#include "remote/shotuploadservice.h"
#include "remote/shotuploadservicesource.h"
#include "remote/languageservice.h"
#include "remote/languageservicesource.h"
#include "remote/systemlogservice.h"
#include "remote/systemlogservicesource.h"
#include "remote/settingsconnectionsservice.h"
#include "remote/settingsconnectionsservicesource.h"
#include "remote/ghcsimulatorservice.h"
#ifdef DECENZA_SIMULATOR
#include "remote/ghcsimulatorservicesource.h"
#endif
#include "core/packageidentity.h"
#include "core/bundledfontregistration.h"
#include <QRemoteObjectHost>
// ---------------------------------------------------------------------------
// Sanitizer report capture
//
// ASan is FATAL: on a use-after-free it SIGABRTs before the app can log, so the
// sanitizer runtime must write its report directly to a file that survives.
//
// Whether this build is instrumented is decided by core/sanitizers.h, included
// before everything else: that decision cannot depend on Qt headers.
#include "core/diagnosticlogging.h"
#include "core/sanitizers.h"

#ifdef DECENZA_SANITIZERS_PRESENT

// These two hooks are called by the sanitizer runtimes during their OWN
// initialisation, from __malloc_init — before libSystem, the C++ runtime and
// main(). Each may only return a pointer to a string literal: a function-local
// static (malloc re-entry) and getenv + snprintf (libc not up) both SIGSEGV'd.
//
// So the paths are compile-time literals in /tmp, which needs no $HOME lookup
// and no mkdir (a missing log_path directory silently falls back to stderr).
// ASAN_OPTIONS / UBSAN_OPTIONS still override these defaults.

// Prefixes; each runtime appends ".<pid>", so concurrent runs never collide.
#define DECENZA_ASAN_LOG  "/tmp/decenza-asan"
#define DECENZA_UBSAN_LOG "/tmp/decenza-ubsan"

extern "C" const char* __asan_default_options()
{
    // halt_on_error stays at ASan's default (fatal): after a use-after-free,
    // everything past the first report is fiction.
    return "log_path=" DECENZA_ASAN_LOG ":print_stacktrace=1:detect_leaks=0";
}

extern "C" const char* __ubsan_default_options()
{
    // Recovering, matching the Debug build's -fsanitize-recover.
    return "log_path=" DECENZA_UBSAN_LOG ":print_stacktrace=1:halt_on_error=0";
}

#endif  // DECENZA_SANITIZERS_PRESENT

#include <QApplication>
#ifdef DECENZA_HAS_WEBVIEW
#include <QtWebView/qtwebviewfunctions.h>
#endif
#include <QQmlApplicationEngine>
#ifdef DECENZA_QML_PROFILING_PORT
#include <QQmlDebuggingEnabler>
#endif
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QScreen>
#include <QIcon>
#include <QTimer>
#include <QEventLoop>
#include <QGuiApplication>
#include <QFont>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFontMetrics>
#include <QAccessible>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QPixmapCache>
#ifdef Q_OS_MACOS
#include <QSslSocket>
#endif
#include <QSysInfo>
#include <memory>
#include <vector>
#include "core/storagelogging.h"
#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QMetaEnum>
#include <QNetworkInformation>
#ifdef Q_OS_MACOS
#include <QProcess>
#endif
#include "version.h"

#ifdef Q_OS_ANDROID
#include <QJniObject>
#include <QJniEnvironment>
#endif

#include "core/asynclogger.h"
#include "core/deviceinfo.h"
#include "core/appsettings.h"
#include "core/settings.h"
#include "core/themeeditoroptions.h"
#include "core/settings_qml.h"   // SettingsForeign — QML singleton registration
#include "core/contextsingletons_qml.h"  // *Foreign — singletons replacing setContextProperty()
#include "core/settings_mqtt.h"
#include "core/settings_autowake.h"
#include "core/settings_hardware.h"
#include "core/settings_ai.h"
#include "core/settings_theme.h"
#include "core/settings_visualizer.h"
#include "core/settings_mcp.h"
#include "core/settings_brew.h"
#include "core/settings_dye.h"
#include "core/settings_network.h"
#include "core/settings_app.h"
#include "core/settings_calibration.h"
#include "core/translationmanager.h"
#include "core/batterymanager.h"
#include "core/memorymonitor.h"
#include "core/accessibilitymanager.h"
#include "core/autowakemanager.h"
#include "core/databasebackupmanager.h"
#include "core/crashhandler.h"
#include "network/crashreporter.h"
#include "core/profilestorage.h"
#include "ble/blemanager.h"
#include "ble/belkaportaldiscovery.h"
#include "ble/blegattqueue.h"
#include "controllers/portalcontroller.h"
// For the [DE1][Simulator] attach line: main.cpp owns the simulator's lifetime.
#include "ble/de1logging.h"
#include "ble/de1device.h"
#include "ble/de1transport.h"
#ifndef Q_OS_IOS
#include "usb/usbmanager.h"
#include "usb/usbscalemanager.h"
#include "usb/usbhotplug.h"
#include "ble/scales/scalelogging.h"
#include "usb/usbdecentscale.h"
#include "usb/serialtransport.h"
#endif
#include "ble/scaledevice.h"
#include "ble/scales/scalefactory.h"
#include "ble/scales/scaletypeids.h"
#include "ble/scales/flowscale.h"
#include "ble/scales/decentscalewifi.h"
#include "ble/refractometers/difluidr1.h"
#include "ble/refractometers/difluidr2.h"
#include "ble/refractometers/difluidrs.h"
#include "ble/refractometers/refractometermodel.h"
#include "ble/refractometers/refractometerdevice.h"
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
#include "ble/transport/corebluetooth/corebluetoothscalebletransport.h" // IWYU pragma: keep
#else
#include "ble/transport/qtscalebletransport.h" // IWYU pragma: keep
#endif
#include "core/fontlogging.h"
#include "core/networklogging.h"
#include "machine/machinestate.h"
#include "machine/sawlogging.h"
#include "machine/weightprocessor.h"
#include "models/shotdatamodel.h"
#include "widget/machinestatussnapshot.h"
#include "models/steamdatamodel.h"
#include "machine/steamhealthtracker.h"
#include "controllers/maincontroller.h"
#include "core/difluidfirmwareupdatecontroller.h"
#include "controllers/firmwareupdater.h"
#include "ble/refractometerrecovery.h"
#include "controllers/profilemanager.h"
#include "controllers/shottimingcontroller.h"
#include "ai/aimanager.h"
#include "ai/aiconversation.h"
#include "screensaver/screensavervideomanager.h"
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
#include "screensaver/iosbrightness.h"
#endif
#include "network/webdebuglogger.h"
#include "core/widgetlibrary.h"
#include "history/shothistoryexporter.h"
#include "history/shothistorystorage.h"
#include "history/shotprojection.h"
#include "mcp/mcpserver.h"
#include "network/remoteaccess.h"
#include "network/relayclient.h"
#include "weather/weathermanager.h"
#include "models/flowcalibrationmodel.h"

#ifdef DECENZA_SIMULATOR
#include "simulator/de1simulator.h"
#include "simulator/simulatedscale.h"
#endif
// DECENZA_SIMULATOR is part of the condition: GHCSimulator guards its own contents on it,
// so every site that names the class has to agree, including under
// `-DDECENZA_SIMULATOR_OVERRIDE=0` on a desktop.
#if (defined(Q_OS_WIN) || defined(Q_OS_MACOS)) && defined(QT_DEBUG) && defined(DECENZA_SIMULATOR)
#include "simulator/ghcsimulator.h"
#endif

using namespace Qt::StringLiterals;

namespace {

const char* graphicsApiName(QSGRendererInterface::GraphicsApi api)
{
    switch (api) {
    case QSGRendererInterface::Software:   return "Software";
    case QSGRendererInterface::OpenGL:     return "OpenGL";
    case QSGRendererInterface::Direct3D11: return "D3D11";
    case QSGRendererInterface::Direct3D12: return "D3D12";
    case QSGRendererInterface::Vulkan:     return "Vulkan";
    case QSGRendererInterface::Metal:      return "Metal";
    case QSGRendererInterface::Null:       return "Null";
    default:                               return "Unknown";
    }
}

// True when the saved scale address is one the BLE/WiFi reconnect ladder can
// actually dial; arming it for the others spins a timer that can only no-op:
//   "usb:" — owned by UsbScaleManager, which reconnects via usbScaleAvailable.
//   "sim:" — the debug simulator's synthetic primary, which
//            BLEManager::tryDirectConnectToScale refuses.
bool scaleAddressIsLadderDialable(const QString& address)
{
    return !address.isEmpty()
        && !address.startsWith(QStringLiteral("usb:"), Qt::CaseInsensitive)
        && !address.startsWith(QStringLiteral("sim:"), Qt::CaseInsensitive);
}

bool scaleAddressIsWifi(const QString& address)
{
    return address.startsWith(QStringLiteral("wifi:"), Qt::CaseInsensitive);
}

// Called from BOTH places that create or re-adopt a WiFi scale driver.
void wireWifiScaleDriver(DecentScaleWifi* wifi, Settings& settings, BLEManager& bleManager)
{
    wifi->setIpResolver([&settings](const QString& host) {
        return settings.network()->wifiScaleIp(host);
    });
    wifi->setIpCacheUpdate([&settings](const QString& host, const QString& ip) {
        settings.network()->setWifiScaleIp(host, ip);
    });
    // Repeating connect failures share BLEManager's per-message warn budget, so
    // the driver's half of a dead reconnect cycle goes quiet with the manager's
    // (unbudgeted, it warned once per 60 s forever).
    wifi->setRepeatFailureSink([&bleManager](const QString& message, bool warn) {
        bleManager.scaleRepeatFailure(
            message,
            warn ? BLEManager::RepeatTier::Warn : BLEManager::RepeatTier::Info,
            QStringLiteral("BLE DecentScaleWifi"));
    });
}

// A desktop install last run before 1.5.6 keeps its data under the old app
// name. Read as a fresh install, it would get a new database here, and that
// database stops 2.1.0's app-name move from ever recovering the old one.
bool hasPreRenameShotDatabase()
{
    const QString currentName = QCoreApplication::applicationName();
    QCoreApplication::setApplicationName(QStringLiteral("Decenza DE1"));
    const QString oldDatabase = ShotHistoryStorage::defaultDatabasePath();
    QCoreApplication::setApplicationName(currentName);
    return QFileInfo::exists(oldDatabase);
}

}  // namespace

#ifdef DECENZA_SANITIZERS_PRESENT
// Fold sanitizer report files into the app's own log, where MCP can reach them.
//
// Called at startup for reports left by a previous run, and at shutdown for
// anything UBSan (which recovers) produced during this one.
void announceSanitizerReports(const QString& whenLabel)
{
    // Matches the literal paths in the __*_default_options hooks above.
    QDir dir(QStringLiteral("/tmp"));
    const QStringList found =
        dir.entryList({QStringLiteral("decenza-asan.*"),
                       QStringLiteral("decenza-ubsan.*")},
                      QDir::Files, QDir::Time);
    int announced = 0;
    int unreadable = 0;
    for (const QString& name : found) {
        if (name.endsWith(QStringLiteral(".reported")))
            continue;
        QFile f(dir.filePath(name));
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            // Counted, or "none pending" below would hide an unreadable report.
            ++unreadable;
            continue;
        }
        // Cap the excerpt; the full path is logged so the rest is findable.
        const QByteArray head = f.read(4000);
        f.close();
        if (head.trimmed().isEmpty()) {
            // An ASan report truncated to zero bytes by the abort: still evidence.
            ++unreadable;
            continue;
        }
        DIAG_WARN(APP, "main").noquote() << "SANITIZER REPORT (" << whenLabel << ") —"
                             << dir.filePath(name) << "\n"
                             << QString::fromUtf8(head).trimmed();
        // The rename stops re-announcement, so its failure must be visible. It
        // fails when the destination exists, which PID reuse makes likely.
        if (!QFile::rename(dir.filePath(name),
                           dir.filePath(name + QStringLiteral(".reported")))) {
            DIAG_WARN(APP, "Sanitizer").noquote()
                << "could not mark" << dir.filePath(name)
                << "as reported — it will be announced again next launch."
                << "Delete it by hand once the finding is dealt with.";
        }
        ++announced;
    }
    if (announced > 0) {
        DIAG_WARN(APP, "Sanitizer").noquote()
            << "announced" << announced << "report(s) from" << whenLabel
            << "- a sanitizer does not write one unless it detected something, so"
            << "treat each as real until the source location says otherwise.";
    }
    if (unreadable > 0) {
        DIAG_WARN(APP, "Sanitizer").noquote()
            << unreadable << "report file(s) in" << dir.path()
            << "could not be read or were empty. Something was written; its"
            << "contents are lost. Inspect them by hand.";
    }
    if (announced == 0 && unreadable == 0) {
        // Say so even when there is nothing, so silence cannot mean either
        // "scanned, found nothing" or "never ran".
        DIAG_DEBUG(APP, "main").noquote() << "Sanitizer report scan (" << whenLabel
                           << "): none pending in" << dir.path();
    }
}
#endif  // DECENZA_SANITIZERS_PRESENT

int main(int argc, char *argv[])
{
    // Install async logger FIRST — it sits at the bottom of the handler chain
    // and does the I/O on a background thread, keeping synchronous logcat
    // writes (~500μs each on Android) off the main thread.
    AsyncLogger::install();

    CrashHandler::install();

    // Read the previous run's crash before WebDebugLogger::install() starts this
    // run's session in debug.log; read after, the submitted narrative was padded
    // with this launch's startup lines (#1937). Not cleared here — QML clears it
    // after the user dismisses the report.
    const CrashHandler::PreviousCrash previousCrash = CrashHandler::previousCrash();
    const bool previousRunCrashed = previousCrash == CrashHandler::PreviousCrash::Pending;
    const QString previousCrashLog = previousRunCrashed ? CrashHandler::readCrashLog() : QString();
    const QString previousDebugLogTail = previousRunCrashed ? CrashHandler::getDebugLogTail() : QString();

    qSetMessagePattern("[LOG] [%{time HH:mm:ss.zzz}] %{message}");

#if defined(Q_OS_MACOS) || defined(Q_OS_IOS)
    // Native AVFoundation backend instead of FFmpeg: the FFmpeg/VideoToolbox
    // backend leaks ~10 MB of Metal/IOSurface memory per video transition
    // (SIGBUS crash after ~15 screensaver videos).
    qputenv("QT_MEDIA_BACKEND", "darwin");
#endif

#ifdef Q_OS_MACOS
    // TLS is Secure Transport, as on iOS (selected after QApplication below). Before
    // macOS 15 its PKCS12 import otherwise goes through the login keychain and prompts
    // for key access (qtls_st.cpp:822-847).
    qputenv("QT_SSL_USE_TEMPORARY_KEYCHAIN", "1");
#endif

    WebDebugLogger::install();

    // Logged only now: the crash check above ran before this run's log existed.
    if (previousCrash == CrashHandler::PreviousCrash::DiscardedOnExit) {
        DIAG_DEBUG(APP, "main") << "Discarded the previous run's crash report: it crashed after main() returned";
    } else if (previousCrash == CrashHandler::PreviousCrash::DiscardFailed) {
        DIAG_WARN(APP, "main") << "The previous run crashed after main() returned, but its crash.log "
                                  "could not be deleted; it will be checked again at every launch";
    }

#ifdef Q_OS_WIN
    // Windows scaling of 125%/150% gives a fractional device pixel ratio, Qt's
    // documented cause of layout/text overflow (doc.qt.io/qt-6/highdpi.html).
    // Round so Theme.scaled() lands on integer device pixels. Must be set
    // before QApplication is constructed. (#1469)
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::RoundPreferFloor);
#endif

#ifdef DECENZA_HAS_WEBVIEW
    // "Needs to be called immediately before the QGuiApplication instance is created";
    // it only does work in static (iOS) builds (qtwebview/src/webview/qtwebviewfunctions.cpp:48-57).
    QtWebView::initialize();
#endif

    QApplication app(argc, argv);
    CrashHandler::refreshDeviceLine();

#ifdef Q_OS_MACOS
    // The app bundles no OpenSSL, so choose Secure Transport rather than let Qt's OpenSSL
    // plugin load whatever libssl it finds (Homebrew's, on a dev Mac).
    if (!QSslSocket::setActiveBackend(QStringLiteral("securetransport"))) {
        DIAG_WARN(NETWORK, "main") << "Secure Transport TLS backend unavailable; HTTPS will not work. Backends:"
                                   << QSslSocket::availableBackends();
    }
#endif

    // --- Bundled UI font (issues #1469, #1537) -----------------------------
    // Decenza ships its own UI font so glyph metrics are deterministic across
    // platforms instead of inheriting each device's system font. Registered
    // before the QML engine loads so all QML UI inherits it.
    //
    // The font is Roboto, RENAMED to "Decenza Sans" (tools/rename_bundled_font.py).
    //
    // HYPOTHESIS, NOT CONFIRMED: a widely distributed name may make family
    // lookup ambiguous on hosts that have it installed, so shaping and
    // rasterization resolve to different files — the "Profile" -> "Proule"
    // signature of #1537. DISCONFIRMING EVIDENCE: a dev Mac WITH a system
    // Roboto rendered correctly under the old name, so a collision is NOT
    // sufficient on its own. The rename is cheap insurance; the per-weight
    // resolution logging below is what will confirm or refute it.
    //
    // The CurveTextRendering block further down attributes #1537 to
    // distance-field re-caching during resize. These two explanations are NOT
    // reconciled — do not treat either as settled.
    //
    // Registration succeeding is NOT evidence the bundled font is in use, so we
    // log what actually resolved.
    {
        const QStringList& fontFiles = BundledFontRegistration::uiFontResources();

        // Collision detector: any host family that could be picked in place of
        // ours, logged BEFORE registration so only the host's own fonts show.
        // Presence is a CORRELATE, NOT PROOF; the per-weight resolution lines
        // below are the evidence.
        {
            QStringList competing;
            for (const QString& family : QFontDatabase::families()) {
                if (family.contains(QLatin1String("Decenza"), Qt::CaseInsensitive)
                    || family.contains(QLatin1String("Roboto"), Qt::CaseInsensitive)) {
                    competing << family;
                }
            }
            if (!competing.isEmpty())
                FONT_LOG_STDERR("Bundled", QStringLiteral("Host families that could collide with the bundled "
                                           "family: %1").arg(competing.join(QStringLiteral(", "))));
        }

        // Log EVERY file's outcome: a weight can quietly register under a foreign
        // family (#1537).
        const QVector<BundledFontRegistration::Font> registrations =
            BundledFontRegistration::registerUiFonts();
        const QString bundledFamily = BundledFontRegistration::primaryFamily(registrations);
        int registeredCount = 0;
        QStringList registeredFiles;
        QStringList registeredFamilies;
        for (const BundledFontRegistration::Font& registration : registrations) {
            const QString& path = registration.resource;
            if (registration.id < 0) {
                FONT_WARN_STDERR("Bundled", QStringLiteral("Failed to register bundled font: %1").arg(path));
                continue;
            }
            const QStringList& families = registration.families;
            if (families.isEmpty()) {
                FONT_WARN_STDERR("Bundled",
                    QStringLiteral("Registered but exposed NO family: %1 — this weight will "
                                   "not be reachable").arg(path));
                continue;
            }
            registeredFiles << path;
            registeredFamilies << families.join(QStringLiteral(", "));
            ++registeredCount;
        }
        const bool oneFamily = !registeredFamilies.isEmpty()
                               && registeredFamilies.count(registeredFamilies.first())
                                      == registeredFamilies.size();
        if (oneFamily) {
            FONT_LOG_STDERR("Bundled", QStringLiteral("Registered %1 file(s) -> %2: %3")
                     .arg(QString::number(registeredFiles.size()),
                          registeredFamilies.first(),
                          registeredFiles.join(QStringLiteral(", "))));
        } else {
            for (qsizetype i = 0; i < registeredFiles.size(); ++i) {
                FONT_LOG_STDERR("Bundled", QStringLiteral("Registered %1 -> %2")
                         .arg(registeredFiles.at(i), registeredFamilies.at(i)));
            }
        }
        if (registeredCount != fontFiles.size()) {
            FONT_WARN_STDERR("Bundled",
                QStringLiteral("PARTIAL registration — %1 of %2 files usable; some weights "
                               "unavailable").arg(registeredCount).arg(fontFiles.size()));
        }

        if (!bundledFamily.isEmpty()) {
            app.setFont(QFont(bundledFamily));
            // Publish to Theme.qml so every font role can state the family explicitly
            // rather than relying on application-font inheritance.
            SettingsTheme::setBundledFontFamily(bundledFamily);
            FONT_INFO_STDERR("Bundled", QStringLiteral("Bundled application font set: %1").arg(bundledFamily));

            // Probe the weights Theme.qml requests THROUGH THIS FAMILY: the default,
            // and bold (five of the eight roles set bold: true).
            //
            // Deliberately NOT Light/Medium: they ship as SEPARATE ID1 families
            // linked by typographic family ID16 (tools/rename_bundled_font.py), so
            // probing them under "Decenza Sans" would fail on healthy machines that
            // register by ID1. They are reported below as their own families.
            struct WeightProbe { const char* label; QFont::Weight weight; };
            static const WeightProbe kProbes[] = {
                {"Regular", QFont::Normal},
                {"Bold",    QFont::Bold},
            };
            bool allWeightsResolved = true;
            QStringList resolved;
            for (const auto& p : kProbes) {
                QFont f(bundledFamily);
                f.setWeight(p.weight);
                const QFontInfo fi(f);
                // The family comparison is the real substitution signal. exactMatch() is
                // informational only: it is false whenever ANY requested attribute (size,
                // style, weight) did not match exactly.
                const bool familyOk = (fi.family() == bundledFamily);
                if (familyOk) {
                    resolved << QStringLiteral("%1 exactMatch=%2")
                                    .arg(QString::fromLatin1(p.label),
                                         fi.exactMatch() ? QStringLiteral("true")
                                                         : QStringLiteral("false"));
                } else {
                    allWeightsResolved = false;
                    FONT_WARN_STDERR("Resolve",
                        QStringLiteral("%1 did NOT resolve to %2 — got %3; text metrics are "
                                       "not deterministic for this weight")
                            .arg(p.label, bundledFamily, fi.family()));
                }
            }
            if (!resolved.isEmpty()) {
                FONT_LOG_STDERR("Resolve",
                    QStringLiteral("Resolved to family=%1: %2")
                        .arg(bundledFamily, resolved.join(QStringLiteral(", "))));
            }
            FONT_LOG_STDERR("Bundled",
                QStringLiteral("Styles available for %1 = %2")
                    .arg(bundledFamily,
                         QFontDatabase::styles(bundledFamily).join(QStringLiteral(", "))));
            // Nothing in Theme.qml requests Light/Medium, so absence is informational.
            QStringList subFamilies;
            for (const char* suffix : {" Light", " Medium"}) {
                const QString sub = bundledFamily + QString::fromLatin1(suffix);
                subFamilies << QStringLiteral("%1 %2").arg(sub,
                    QFontDatabase::families().contains(sub) ? QStringLiteral("present")
                                                            : QStringLiteral("ABSENT"));
            }
            FONT_LOG_STDERR("Bundled",
                QStringLiteral("Sub-families: %1").arg(subFamilies.join(QStringLiteral(", "))));

            // Probe metric at a FIXED 14px and fixed string so it is comparable
            // between machines' logs. The string mirrors shothistory.helpey's English
            // fallback (a grid cell that overflowed in #1469) as a stable yardstick,
            // not a live measurement. Tagged when resolution failed, so a delta is
            // not misread as a rendering difference.
            QFont metricFont(bundledFamily);
            metricFont.setPixelSize(14);
            const qreal probe = QFontMetricsF(metricFont)
                                    .horizontalAdvance(QStringLiteral("Extraction yield (%)"));
            FONT_LOG_STDERR("Probe",
                QStringLiteral("Probe advance \"Extraction yield (%)\" @14px = %1%2")
                    .arg(probe, 0, 'f', 2)
                    .arg(allWeightsResolved
                             ? QString()
                             : QStringLiteral(" [FALLBACK FONT — not comparable]")));
        } else {
            FONT_WARN_STDERR("Bundled",
                QStringLiteral("No bundled font registered (bundled font resource missing "
                               "from build) — falling back to platform default"));
        }
    }

    // Symbol fallback face, registered separately from the four weights above so it
    // cannot corrupt the registration count or the probe metric.
    //
    // Decenza Sans carries 927 glyphs and no symbols; Noto Sans Math supplies all
    // seven the app uses (→ ← ↗ ↕ ▶ ◀ ⧉). Chained AFTER the bundled family in
    // Theme's font roles, so it only fills a gap, and stays monochrome.
    {
        const BundledFontRegistration::Font registration = BundledFontRegistration::registerSymbolFont();
        const QString symbol = BundledFontRegistration::symbolFamily(registration);
        if (symbol.isEmpty()) {
            // Not fatal, but otherwise invisible: the glyphs still draw from the host.
            FONT_WARN_STDERR("Symbol",
                QStringLiteral("Symbol fallback did not register — symbols will come from the "
                               "platform fallback and vary between machines"));
        } else {
            SettingsTheme::setSymbolFontFamily(symbol);
            FONT_LOG_STDERR("Symbol", QStringLiteral("Symbol fallback registered: %1").arg(symbol));

            // Also chain it on the APPLICATION font, which an element setting only
            // font.pixelSize inherits (ValueInput's gear hint). Re-set: the app font
            // was assigned above, before this face existed.
            const QString primary = SettingsTheme::bundledFontFamily();
            if (!primary.isEmpty()) {
                app.setFont(BundledFontRegistration::applicationFont(primary, symbol));
            }
        }
    }

// Q_OS_LINUX is also defined on Android (qsystemdetection.h:46), so Android is excluded
// explicitly — from v2.0.0 to 2.0.8 it ran curve text, the mobile cost described below.
#if (defined(Q_OS_MACOS) || defined(Q_OS_WIN) || defined(Q_OS_LINUX)) && !defined(Q_OS_ANDROID)
    // Use CurveTextRendering (Qt 6.7+) on all resizable desktop platforms. It
    // renders glyphs as bezier curves on the GPU, with no distance-field cache:
    //
    //   * Windows/Linux "fi" ligature glitch (#1537): QtTextRendering re-caches
    //     glyphs during resize, and at certain widths "Profile" briefly reads
    //     "Proule".
    //
    //   * macOS Apple Color Emoji crash: colour-font glyphs fall back to
    //     QSGTextMaskMaterial, which hits PNGReadPlugin::InitializePluginData →
    //     CopyEmojiImage and crashes on QSGRenderThread. Curve rendering REDUCES
    //     but does NOT eliminate this (a 2026-07-18 crash ran through
    //     QSGTextMaskMaterial with Curve active). The real defence is routing
    //     externally-sourced strings through Theme.replaceEmojiWithImg(); text
    //     that skips it (GitHub release notes in a plain TextArea) is the exposure.
    //
    // Mobile keeps Qt's default: fullscreen windows don't resize, and curve
    // rendering costs GPU. The CopyEmojiImage crash has only been seen on macOS.
    QQuickWindow::setTextRenderType(QQuickWindow::CurveTextRendering);
#endif
    {
        // Every platform, so a field log says which text renderer is active.
        auto actual = QQuickWindow::textRenderType();
        FONT_LOG_STDERR("TextRender",
            QStringLiteral("Text render type: %1 (%2)")
                .arg(actual == QQuickWindow::CurveTextRendering ? QStringLiteral("Curve")
                     : actual == QQuickWindow::QtTextRendering  ? QStringLiteral("QtText")
                                                                : QStringLiteral("Native"))
                .arg(static_cast<int>(actual)));
    }

#ifdef Q_OS_MACOS
    // Diagnostic for the CopyEmojiImage crash.
    macos_probeEmojiFont();
#endif

    app.setOrganizationName("DecentEspresso");
    app.setOrganizationDomain("decentespresso.com");
    app.setApplicationName("Decenza");
    app.setApplicationVersion(VERSION_STRING);

    // Before any settings or database migration runs: data older than the
    // upgrade floor is refused and left exactly as it is.
    auto floorProbe = ShotHistoryStorage::probeUpgradeFloor(ShotHistoryStorage::defaultDatabasePath());
    if (floorProbe == ShotHistoryStorage::UpgradeFloorProbe::NoDatabase && hasPreRenameShotDatabase()) {
        DIAG_WARN(STORAGE, "UpgradeFloor") << "shot database found only under the pre-1.5.6 app name";
        floorProbe = ShotHistoryStorage::UpgradeFloorProbe::BelowFloor;
    }
    switch (floorProbe) {
    case ShotHistoryStorage::UpgradeFloorProbe::BelowFloor: {
        DIAG_WARN(STORAGE, "UpgradeFloor") << "shot database is below schema"
            << UpgradeFloor::kSchemaVersion << "- showing the install-"
            << UpgradeFloor::kSteppingStoneRelease << "notice and exiting without changes";
        QQmlApplicationEngine notice;
        notice.setInitialProperties({{QStringLiteral("steppingStoneRelease"),
                                      QString::fromLatin1(UpgradeFloor::kSteppingStoneRelease)}});
        notice.load(QUrl(u"qrc:/qt/qml/Decenza/qml/UpgradeFloorNotice.qml"_s));
        if (notice.rootObjects().isEmpty())
            return 1;
        return app.exec();
    }
    case ShotHistoryStorage::UpgradeFloorProbe::Unknown:
        DIAG_WARN(STORAGE, "UpgradeFloor") << "could not read the shot database's schema version -"
            << "continuing; the database layer refuses it before writing if it is below the floor";
        break;
    case ShotHistoryStorage::UpgradeFloorProbe::NoDatabase:
    case ShotHistoryStorage::UpgradeFloorProbe::Supported:
        break;
    }

    // Growth via QML Image elements can reach 100+ MB on devices with many
    // emoji/icon SVGs, and iPad 7,4 has 3 GB RAM.
    QPixmapCache::setCacheLimit(32 * 1024);  // 32 MB in KB

    // Must be before QML engine creation
    QQuickStyle::setStyle("Material");

    DIAG_DEBUG(APP, "main") << "App started - version" << VERSION_STRING << "build" << versionCode()
#ifdef QT_NO_DEBUG
             << "(release)"
#else
             << "(debug)"
#endif
             << "built" << __DATE__ << __TIME__
             << "at" << QDateTime::currentDateTime().toString(Qt::ISODate);

    // Say which sanitizers are compiled in: a sanitizer silently not applied
    // produces the same clean run as code with no defects.
    {
        QStringList activeSanitizers;
        // CMake-defined first — core/sanitizers.h explains why compiler macros
        // alone cannot answer this on GCC + UBSan.
#if defined(DECENZA_ASAN_ACTIVE)
        activeSanitizers << QStringLiteral("ASan");
#endif
#if defined(DECENZA_UBSAN_ACTIVE)
        activeSanitizers << QStringLiteral("UBSan");
#endif
#if defined(__has_feature)
#  if __has_feature(address_sanitizer)
        if (!activeSanitizers.contains(QStringLiteral("ASan")))
            activeSanitizers << QStringLiteral("ASan");
#  endif
#  if __has_feature(undefined_behavior_sanitizer)
        if (!activeSanitizers.contains(QStringLiteral("UBSan")))
            activeSanitizers << QStringLiteral("UBSan");
#  endif
#  if __has_feature(thread_sanitizer)
        activeSanitizers << QStringLiteral("TSan");
#  endif
#endif
        // GCC spells these as predefined macros rather than __has_feature.
#if defined(__SANITIZE_ADDRESS__)
        if (!activeSanitizers.contains(QStringLiteral("ASan")))
            activeSanitizers << QStringLiteral("ASan");
#endif
#if defined(__SANITIZE_THREAD__)
        if (!activeSanitizers.contains(QStringLiteral("TSan")))
            activeSanitizers << QStringLiteral("TSan");
#endif
        if (activeSanitizers.isEmpty())
            DIAG_DEBUG(APP, "Sanitizers") << "none (uninstrumented build)";
        else
            DIAG_DEBUG(APP, "main").noquote() << "Sanitizers active:" << activeSanitizers.join(QStringLiteral(", "))
                               << "- a clean run means something in this build";
    }

#ifdef DECENZA_SANITIZERS_PRESENT
    announceSanitizerReports(QStringLiteral("previous run"));

    // UBSan recovers, so scan again on the way out to put THIS run's findings in
    // this session's log. ASan aborts, so aboutToQuit never runs for it.
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, []() {
        announceSanitizerReports(QStringLiteral("this run"));
    });
#endif
    DIAG_DEBUG(APP, "Platform") << QSysInfo::prettyProductName().simplified()
             << "arch:" << QSysInfo::currentCpuArchitecture()
             << "kernel:" << QSysInfo::kernelType() << QSysInfo::kernelVersion();
    if (QScreen *screen = QGuiApplication::primaryScreen()) {
        // Logged so a reporter's debug log shows the scale/DPI their box ran at
        // (font/layout overflow reports, e.g. #1469).
        DIAG_DEBUG(APP, "Display") << screen->name()
                 << "devicePixelRatio:" << screen->devicePixelRatio()
                 << "logicalDPI:" << screen->logicalDotsPerInch()
                 << "physicalDPI:" << screen->physicalDotsPerInch()
                 << "geometry:" << screen->geometry()
                 << "availableGeometry:" << screen->availableGeometry();
    }
#ifdef Q_OS_ANDROID
    {
        const DeviceInfo::AndroidBuild build = DeviceInfo::androidBuild();
        DIAG_DEBUG(APP, "SDK") << "Android" << build.release
                 << "SDK:" << build.sdkInt
                 << "device:" << build.manufacturer << build.model;

        // Screen-reader fingerprint. TalkBack updates independently of the OS and
        // has regressed our typing echo (issue #1300) with no OS/settings change.
        // Its *internal* toggles (keyboard echo, verbosity) are private prefs; only
        // these system-level settings are readable.
        QJniObject activity = QNativeInterface::QAndroidApplication::context();
        if (activity.isValid()) {
            QJniObject resolver = activity.callObjectMethod(
                "getContentResolver", "()Landroid/content/ContentResolver;");
            QJniEnvironment().checkAndClearExceptions();
            auto secureSetting = [&](const char *key) -> QString {
                if (!resolver.isValid())
                    return QStringLiteral("?");
                QJniObject jkey = QJniObject::fromString(QString::fromLatin1(key));
                QJniObject val = QJniObject::callStaticObjectMethod(
                    "android/provider/Settings$Secure", "getString",
                    "(Landroid/content/ContentResolver;Ljava/lang/String;)Ljava/lang/String;",
                    resolver.object(), jkey.object());
                QJniEnvironment().checkAndClearExceptions();
                return val.isValid() ? val.toString() : QString();
            };
            const QString services = secureSetting("enabled_accessibility_services");
            DIAG_DEBUG(ACCESSIBILITY, "main") << "Accessibility settings:"
                     << "enabled=" << secureSetting("accessibility_enabled")
                     << "touchExploration=" << secureSetting("touch_exploration_enabled")
                     << "QAccessible.isActive=" << QAccessible::isActive();
            DIAG_DEBUG(ACCESSIBILITY, "main") << "Accessibility services:"
                     << (services.isEmpty() ? QStringLiteral("none") : services);

            // TalkBack version. getPackageInfo throws NameNotFound for an absent package.
            const QString pkg = services.section(u'/', 0, 0).section(u':', 0, 0).trimmed();
            if (!pkg.isEmpty()) {
                QJniObject pm = activity.callObjectMethod(
                    "getPackageManager", "()Landroid/content/pm/PackageManager;");
                QJniEnvironment().checkAndClearExceptions();
                if (pm.isValid()) {
                    QJniObject info = pm.callObjectMethod(
                        "getPackageInfo", "(Ljava/lang/String;I)Landroid/content/pm/PackageInfo;",
                        QJniObject::fromString(pkg).object(), 0);
                    QJniEnvironment().checkAndClearExceptions();
                    if (info.isValid()) {
                        QJniObject ver = info.getObjectField<jstring>("versionName");
                        QJniEnvironment().checkAndClearExceptions();
                        DIAG_DEBUG(APP, "main") << "Screen reader package:" << pkg
                                 << "version:" << (ver.isValid() ? ver.toString() : QString());
                    }
                }
            }

            // Per-service configuration: AccessibilityServiceInfo.toString() dumps
            // the event types it subscribes to, capabilities, feedbackType and flags.
            QJniObject am = activity.callObjectMethod(
                "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;",
                QJniObject::fromString(QStringLiteral("accessibility")).object());
            QJniEnvironment().checkAndClearExceptions();
            if (am.isValid()) {
                QJniObject list = am.callObjectMethod(
                    "getEnabledAccessibilityServiceList", "(I)Ljava/util/List;",
                    (jint)0xFFFFFFFF);  // FEEDBACK_ALL_MASK
                QJniEnvironment().checkAndClearExceptions();
                if (list.isValid()) {
                    const jint n = list.callMethod<jint>("size", "()I");
                    for (jint i = 0; i < n; ++i) {
                        QJniObject svc = list.callObjectMethod(
                            "get", "(I)Ljava/lang/Object;", i);
                        QJniEnvironment().checkAndClearExceptions();
                        if (svc.isValid())
                            DIAG_DEBUG(APP, "main") << "A11y service config:" << svc.toString();
                    }
                }
            }
        }
    }
#endif

#ifdef Q_OS_MACOS
    // Re-register the app bundle with Launch Services when the version changes
    // so macOS picks up the new icon instead of serving a stale cached one.
    {
        AppSettings s;
        QString lastRegistered = s.value("internal/lastIconRegisteredVersion").toString();
        if (lastRegistered != VERSION_STRING) {
            QString bundlePath = QCoreApplication::applicationDirPath() + "/../..";
            QProcess::startDetached(
                "/System/Library/Frameworks/CoreServices.framework"
                "/Versions/A/Frameworks/LaunchServices.framework"
                "/Versions/A/Support/lsregister",
                {"-f", QFileInfo(bundlePath).canonicalFilePath()});
            s.setValue("internal/lastIconRegisteredVersion", VERSION_STRING);
            DIAG_DEBUG(APP, "main") << "Re-registered app bundle with Launch Services for icon refresh";
        }
    }
#endif

    // Always on: helps diagnose ANRs on slow devices.
    QElapsedTimer startupTimer;
    startupTimer.start();
    auto checkpoint = [&startupTimer](const char* label) {
        // Not bracketed: a leading "[token]" is subsystem-marker grammar.
        DIAG_DEBUG(APP, "main").noquote() << QStringLiteral("Startup timing: %1 - %2 ms")
                                  .arg(label).arg(startupTimer.elapsed());
    };

    if (previousRunCrashed) {
        // The trailing end marker is NOT redundant with the one inside
        // previousCrashLog: writeCrashLog() can die before writing its own closer
        // (it demangles from a signal handler), and this line closes the block for
        // the NEXT report's CrashHandler::getDebugLogTail(), which strips it.
        DIAG_WARN(APP, "main") << "=== PREVIOUS CRASH DETECTED ===";
        DIAG_WARN(APP, "main").noquote() << previousCrashLog;
        DIAG_WARN(APP, "main") << CrashHandler::kReportEnd;
    }
    checkpoint("Crash check done");

    Settings settings;
    settings.theme()->initSystemThemeDetection();

    // Font size overrides (the [Font] block above runs before Settings exists).
    // Only changed roles are reported, so stock logs nothing (#1469).
    {
        const QVariantMap overrides = settings.theme()->fontSizeOverrides();
        if (!overrides.isEmpty()) {
            QStringList parts;
            for (auto it = overrides.constBegin(); it != overrides.constEnd(); ++it) {
                parts << QStringLiteral("%1=%2 (default %3)")
                             .arg(it.key())
                             .arg(it.value().toInt())
                             .arg(SettingsTheme::fontSizeDefaults().value(it.key()));
            }
            FONT_LOG_STDERR("Overrides", QStringLiteral("Font size overrides: %1").arg(parts.join(QStringLiteral(", "))));
        }
    }

    checkpoint("Settings");

    // Shared to avoid per-class NAM overhead (connection pooling, reduced thread count).
    QNetworkAccessManager sharedNetworkManager;

    // Monitor network reachability so the debug log captures connectivity
    // changes that race with long-running downloads (issue #1089). Best-effort:
    // load fails on platforms without a backend.
    const auto reachabilityName = [](QNetworkInformation::Reachability r) {
        const char* key = QMetaEnum::fromType<QNetworkInformation::Reachability>()
                              .valueToKey(static_cast<int>(r));
        return key ? QString::fromLatin1(key)
                   : QStringLiteral("Unknown(%1)").arg(static_cast<int>(r));
    };
    if (QNetworkInformation::loadDefaultBackend()) {
        if (auto* info = QNetworkInformation::instance()) {
            NETWORK_INFO_STDERR("Reachability", QStringLiteral("Initial reachability: %1")
                    .arg(reachabilityName(info->reachability())));
            QObject::connect(info, &QNetworkInformation::reachabilityChanged,
                             [reachabilityName](QNetworkInformation::Reachability r) {
                NETWORK_INFO_STDERR("Reachability", QStringLiteral("Reachability changed -> %1")
                            .arg(reachabilityName(r)));
            });
        }
    } else {
        // DEBUG, not WARN: a permanent, unfixable condition on such platforms.
        NETWORK_LOG_STDERR("Reachability",
            QStringLiteral("QNetworkInformation backend unavailable on this platform — "
                           "connectivity changes will not be logged"));
    }

    TranslationManager translationManager(&sharedNetworkManager, &settings);
    checkpoint("TranslationManager");
    // Before BLEManager: a saved WiFi scale is probed during startup, and its permission
    // request is dropped if this does not exist yet.
    LocalNetworkAccess localNetworkAccess;
    BLEManager bleManager;

    // Two switches, deliberately kept apart:
    //   simulationMode        — "no DE1 attached". Disables DE1 BLE only.
    //   simulatedScaleEnabled — "Simulated Scale". Blocks real scale connects,
    //                           because the simulator owns the weight stream.
    //
    // The AND is load-bearing: simulatedScaleEnabled defaults to TRUE everywhere,
    // but the SimulatedScale exists ONLY inside `if (simulationMode())` below, and
    // the Settings row is `visible: Settings.app.simulationMode`. Alone it would
    // block every real scale with no simulated scale and no visible switch.
    const auto applyScaleSimulated = [&bleManager, &settings]() {
        bleManager.setScaleSimulated(settings.app()->simulationMode()
                                     && settings.app()->simulatedScaleEnabled());
    };
    bleManager.setDisabled(settings.app()->simulationMode());
    applyScaleSimulated();
    QObject::connect(settings.app(), &SettingsApp::simulatedScaleEnabledChanged,
                     &bleManager, applyScaleSimulated);
    QObject::connect(settings.app(), &SettingsApp::simulationModeChanged,
                     &bleManager, applyScaleSimulated);

    DE1Device de1Device;
    de1Device.setSettings(settings.hardware());  // Heater calibration sent to firmware
    // D9: wire the persisted dual-HIGH-incapable classification store BEFORE any
    // BLE connect, so a known-weak device starts both links at BALANCED.
    bleManager.setSettings(settings.hardware());
    bleManager.setSavedScaleAddresses([&settings] { return settings.knownScaleAddresses(); });
    // For user-visible BLE error strings; debug-log lines stay English.
    bleManager.setTranslationManager(&translationManager);
    DIAG_DEBUG(APP, "main") << "Simulation mode:" << (settings.app()->simulationMode() ? "ON" : "off");
    de1Device.setSimulationMode(settings.app()->simulationMode());
    std::unique_ptr<ScaleDevice> physicalScale;
    FlowScale flowScale;  // Virtual scale using DE1 flow data (fallback when no BLE scale)
    ShotDataModel shotDataModel;
    SteamDataModel steamDataModel;
    SteamHealthTracker steamHealthTracker;
    MachineState machineState(&de1Device);
    machineState.setSettings(&settings);
    machineState.setScale(&flowScale);  // Start with FlowScale, switch to physical scale if found
    flowScale.setSettings(&settings);
    ProfileStorage profileStorage;
#ifndef Q_OS_IOS
    USBManager usbManager;
    UsbScaleManager usbScaleManager;
#endif
    checkpoint("Core objects");
    MainController mainController(&sharedNetworkManager, &settings, &de1Device, &machineState, &shotDataModel, &profileStorage);
    mainController.setSteamDataModel(&steamDataModel);
    mainController.setSteamHealthTracker(&steamHealthTracker);
    mainController.setTranslationManager(&translationManager);  // for LiveSteamCoach cue i18n
    checkpoint("MainController");

    // Publishes machine phase/temp/last-shot to platform-shared storage for
    // the iOS/Android Home Screen widget.
    MachineStatusSnapshot machineStatusSnapshot(&de1Device, &machineState);
    // shotPersisted fires once a LIVE shot is stored successfully: post
    // SAW-settling, espresso only, and regardless of the post-shot-review
    // setting. generateFakeShotData() does not emit it, so a simulated shot
    // leaves the tile alone.
    //
    // It carries the yield and duration that went into the row. shotDataModel's
    // stopTime is written ONLY by the stop-at-weight path, so any other ending
    // left a -1 sentinel that WidgetLastShot::make() rejected (#1658).
    QObject::connect(&mainController, &MainController::shotPersisted,
                     &machineStatusSnapshot,
                     [&machineStatusSnapshot](qint64, double durationSec, double yieldG) {
                         // setLastShot takes (yield, duration); the signal carries
                         // (duration, yield) to match its siblings in onShotEnded().
                         machineStatusSnapshot.setLastShot(yieldG, durationSec);
                     });

    ShotTimingController timingController(&de1Device);
    timingController.setScale(&flowScale);  // Start with FlowScale, switch to physical if found
    timingController.setSettings(&settings);
    timingController.setMachineState(&machineState);
    machineState.setTimingController(&timingController);
    mainController.setTimingController(&timingController);
    mainController.setBLEManager(&bleManager);
    mainController.setFlowScale(&flowScale);

    QObject::connect(&timingController, &ShotTimingController::weightSampleReady,
                     &shotDataModel, qOverload<double, double, double>(&ShotDataModel::addWeightSample));
    QObject::connect(&timingController, &ShotTimingController::weightSourceUsed,
                     &shotDataModel, &ShotDataModel::recordWeightSource);
    QObject::connect(&timingController, &ShotTimingController::weightBaselineReady,
                     &shotDataModel, qOverload<double, double>(&ShotDataModel::addWeightSample));

    // Batch shotTimeChanged onto the 33ms flush timer, keeping QML binding
    // evaluation out of the BLE signal handler.
    QObject::connect(&shotDataModel, &ShotDataModel::flushed,
                     &timingController, &ShotTimingController::shotTimeChanged);

    // SAW learning is keyed per (profile, scale), and "scale" must be the scale that
    // actually served the shot. When the WiFi-primary Half Decent Scale falls back to
    // BLE, setPrimaryScale() is deliberately skipped (isFallbackConnect), so
    // settings.scaleType() keeps answering "decent-wifi" while samples arrive over BLE.
    // Observed on-device: four consecutive BLE-served shots logged scale="decent-wifi".
    //
    // Resolved by MachineState::activeScaleType(), the scale wired into the shot path —
    // NOT main()'s physicalScale, which a USB scale never occupies. The Calibration tab
    // and reset_saw_learning action=profile read the same property, so the pool being
    // trained is the pool the user sees and can clear.

    // The SAW key is resolved at shot START (prediction model, sensor lag) and ~40 s
    // later at learning time (pool to write), and main() swaps the serving scale on
    // device events in between. Latch it once, alongside ProfileManager::latchForShot().
    QString sawScaleKeyForShot;

    // The basket segment of the SAW key, latched for the same reason.
    QString sawBasketKeyForShot;

    QObject::connect(&timingController, &ShotTimingController::sawLearningComplete,
                     [&settings, &mainController, &machineState, &sawScaleKeyForShot,
                      &sawBasketKeyForShot](
                             double drip, double flowAtStop, double overshoot, double predictedDrip) {
                         // Prefer the latched key; empty only without a cycle start.
                         const QString liveScaleType = machineState.activeScaleType();
                         const QString scaleType = sawScaleKeyForShot.isEmpty()
                                                       ? liveScaleType : sawScaleKeyForShot;
                         if (!sawScaleKeyForShot.isEmpty() && liveScaleType != sawScaleKeyForShot) {
                             SAW_WARN_STDERR("Learning",
                                 QStringLiteral("Scale changed mid-shot: predicted with %1 but now "
                                                "serving %2 — learning under the former")
                                     .arg(sawScaleKeyForShot, liveScaleType));
                         }
                         const QString profileFilename = mainController.profileManager()->baseProfileName();
                         // Same latch-or-live rule as the scale key above.
                         const QString basketKey = sawBasketKeyForShot.isEmpty()
                                                       ? settings.calibration()->currentBasketKey()
                                                       : sawBasketKeyForShot;
                         // Report the worker's prediction. Recomputing here uses a shorter history.
                         SAW_LOG_STDERR("Learning",
                             QStringLiteral("Accuracy: predictedDrip=%1 g actualDrip=%2 g "
                                            "delta=%3 g overshoot=%4 g flow=%5 g/s "
                                            "scale=%6 profile=%7 basket=%8")
                                 .arg(predictedDrip, 0, 'f', 2).arg(drip, 0, 'f', 2)
                                 .arg(drip - predictedDrip, 0, 'f', 2).arg(overshoot, 0, 'f', 2)
                                 .arg(flowAtStop, 0, 'f', 2).arg(scaleType, profileFilename, basketKey));
                         settings.calibration()->addSawLearningPoint(drip, flowAtStop, scaleType, overshoot,
                                                                    profileFilename, basketKey);
                     });

    QObject::connect(&timingController, &ShotTimingController::sawSettlingChanged,
                     &mainController, &MainController::sawSettlingChanged);

    QObject::connect(&machineState, &MachineState::shotEnded,
                     &timingController, &ShotTimingController::endShot);

    // Waits for SAW settling if needed
    QObject::connect(&timingController, &ShotTimingController::shotProcessingReady,
                     &mainController, &MainController::onShotEnded);

    checkpoint("ShotTimingController wiring");

    // Weight processor on dedicated worker thread — isolates LSLR + SOW decisions
    // from main thread stalls (GC pauses, remaining synchronous I/O).
    WeightProcessor weightProcessor;
    QThread weightThread;
    weightThread.setObjectName(QStringLiteral("WeightProcessor"));
    weightProcessor.moveToThread(&weightThread);
    weightThread.start();

    // Initially FlowScale; reconnected when a physical scale is found
    QObject::connect(&flowScale, &ScaleDevice::weightSampleReceived,
                     &weightProcessor, &WeightProcessor::processWeight);

    // WeightProcessor → DE1Device: stop-at-weight. DirectConnection on the worker, then a
    // Qt::HighEventPriority event, so the stop jumps ahead of normal-priority events already
    // queued on the main thread (e.g. D-Flow setpoint writes) — a 4+ second delay on slow devices.
    QObject::connect(&weightProcessor, &WeightProcessor::stopNow,
                     &weightProcessor, [&de1Device](qint64 sawTriggerMs) {
                         QCoreApplication::postEvent(&de1Device,
                             new SawStopEvent(sawTriggerMs),
                             Qt::HighEventPriority);
                     }, Qt::DirectConnection);

    // For QML "Target reached" display
    QObject::connect(&weightProcessor, &WeightProcessor::stopNow,
                     &machineState, [&machineState](qint64) {
                         emit machineState.targetWeightReached();
                     });

    // SAW bypassed (untared cup). A main-thread context (&machineState) runs the lambda there.
    QObject::connect(&weightProcessor, &WeightProcessor::untaredCupDetected,
                     &machineState, [&machineState]() {
                         emit machineState.sawBypassed();
                     });

    // Re-anchor the graph on the zero that actually arrived. MachineState::tareCompleted
    // fires when the tare COMMAND goes out; a pre-tare reading landing in the tens of ms
    // before the zero becomes the spike filter's anchor — a logged shot rejected the real
    // 0.1 g against a stale 141.1 g at 534 g/s, three times.
    QObject::connect(&weightProcessor, &WeightProcessor::tareLanded,
                     &shotDataModel, [&shotDataModel]() { shotDataModel.clearWeightData(); });

    QObject::connect(&weightProcessor, &WeightProcessor::stopNow,
                     &shotDataModel, [&timingController, &shotDataModel](qint64) {
                         shotDataModel.markStopAt(timingController.shotTime());
                     });

    // Per-frame weight exit; the BLE write happens on the main thread.
    QObject::connect(&weightProcessor, &WeightProcessor::skipFrame,
                     &de1Device, [&de1Device](int) { de1Device.skipToNextFrame(); });

    QObject::connect(&weightProcessor, &WeightProcessor::sawTriggered,
                     &timingController, &ShotTimingController::onSawTriggered);

    QObject::connect(&weightProcessor, &WeightProcessor::skipFrame,
                     &timingController, &ShotTimingController::recordWeightExit);

    QObject::connect(&weightProcessor, &WeightProcessor::flowRatesReady,
                     &timingController, &ShotTimingController::onWeightSample);

    QObject::connect(&weightProcessor, &WeightProcessor::flowRatesReady,
                     &machineState, [&machineState](double, double flowRate, double) {
                         machineState.updateCachedFlowRates(flowRate);
                     });

    // The shot's post-tare zero offset, so the live readout, MQTT and MCP report the
    // same weight SAW stops on and the shot record saves.
    QObject::connect(&weightProcessor, &WeightProcessor::preShotZeroOffsetChanged,
                     &machineState, &MachineState::updatePreShotZeroOffset);
    QObject::connect(&weightProcessor, &WeightProcessor::preShotZeroOffsetChanged,
                     &timingController, &ShotTimingController::setAppliedZeroOffset);

    QObject::connect(&timingController, &ShotTimingController::sampleReady,
                     &weightProcessor, [&weightProcessor](double, double pressure, double flow, double,
                         double, double, double, int frameNumber, bool) {
                         // Runs on the weight worker thread (context &weightProcessor).
                         // pressure/flow feed the step-exit arbiter (mixed-frame race guard).
                         weightProcessor.setCurrentFrame(frameNumber, pressure, flow);
                     });

    // IMPORTANT: MainController::onEspressoCycleStarted runs BEFORE this lambda
    // (connected earlier) and calls tare() synchronously, so isTareComplete() is
    // already true. setTareComplete(true) rides the SAME queued invocation as
    // startExtraction(), which resets m_tareComplete=false; a separate queued
    // setTareComplete would arrive first and the tare would be lost.
    QObject::connect(&machineState, &MachineState::espressoCycleStarted,
                     [&weightProcessor, &machineState, &settings, &mainController, &timingController,
                      &sawScaleKeyForShot, &sawBasketKeyForShot]() {
                         // Freeze the resolved target + dose for the shot
                         // (add-yield-ratio-anchor Decision 9), so no late write
                         // (dose capture, bean switch, recipe activation, MCP/web
                         // anchor write, profile load) can reach the worker through
                         // the ungated forwarder below and move the live SAW target.
                         mainController.profileManager()->latchForShot();

                         // Per-(profile, scale, basket) lookup falls back to the global
                         // bootstrap / pool / scale default until the triple graduates
                         // (kSawMinMediansForGraduation committed batches). The "Model:" log
                         // line records which source drives this shot's predictions.
                         //
                         // The committed (drip, flow) pairs go straight into the snapshot that
                         // fires the stop (see addSawPerPairEntry's commit step).
                         double targetWeight = machineState.targetWeight();
                         QString scaleType = machineState.activeScaleType();
                         sawScaleKeyForShot = scaleType;  // latched for the learning path
                         const QString basketKey = settings.calibration()->currentBasketKey();
                         sawBasketKeyForShot = basketKey;  // latched for the same reason
                         QString profileFilename = mainController.profileManager()->baseProfileName();
                         bool converged = settings.calibration()->isSawConverged(scaleType);
                         int maxEntries = converged ? 12 : 8;
                         const auto entries = settings.calibration()->sawLearningEntriesFor(profileFilename, scaleType, maxEntries, basketKey);
                         const QString modelSource = settings.calibration()->sawModelSource(profileFilename, scaleType, basketKey);
                         const double currentLag = settings.calibration()->sawLearnedLagFor(profileFilename, scaleType, basketKey);
                         SAW_LOG_STDERR("Learning",
                             QStringLiteral("Model: source=%1 lag=%2 s profile=%3 scale=%4 basket=%5 historyN=%6")
                                 .arg(modelSource).arg(currentLag, 0, 'f', 3)
                                 .arg(profileFilename, scaleType, basketKey).arg(entries.size()));
                         QVector<double> drips, flows;
                         drips.reserve(entries.size());
                         flows.reserve(entries.size());
                         for (const auto& e : entries) {
                             drips.append(e.first);
                             flows.append(e.second);
                         }

                         QVector<double> frameExitWeights;
                         // Parallel to frameExitWeights: lets the step-exit arbiter avoid
                         // double frame-advances on frames with both a weight exit and a
                         // firmware pressure/flow exit.
                         QVector<FrameExitCondition> frameExitConditions;
                         const Profile& profile = mainController.profileManager()->currentProfile();
                         int preinfuseFrameCount = profile.preinfuseFrameCount();
                         {
                             const auto& steps = profile.steps();
                             frameExitWeights.reserve(steps.size());
                             frameExitConditions.reserve(steps.size());
                             for (const auto& step : steps) {
                                 frameExitWeights.append(step.exitWeight);
                                 frameExitConditions.append(FrameExitCondition::fromExitFields(
                                     step.exitIf, step.exitType,
                                     step.exitPressureOver, step.exitPressureUnder,
                                     step.exitFlowOver, step.exitFlowUnder));
                             }
                         }

                         bool tareComplete = timingController.isTareComplete();
                         double sensorLagSeconds = SettingsCalibration::sensorLag(scaleType);

                         QMetaObject::invokeMethod(&weightProcessor,
                             [&weightProcessor, targetWeight, preinfuseFrameCount, frameExitWeights, frameExitConditions, drips, flows, converged, tareComplete, sensorLagSeconds]() {
                                 weightProcessor.configure(targetWeight, preinfuseFrameCount, frameExitWeights, frameExitConditions, drips, flows, converged,
                                                           sensorLagSeconds);
                                 weightProcessor.startExtraction();
                                 if (tareComplete) {
                                     weightProcessor.setTareComplete(true);
                                 }
                             }, Qt::QueuedConnection);
                     });

    // Auto-tare during "flow before" phase: clear stale cup-weight data.
    // resetForRetare() must NOT call setTareComplete() — see the ordering comment above.
    QObject::connect(&machineState, &MachineState::flowBeforeAutoTare,
                     [&weightProcessor]() {
                         QMetaObject::invokeMethod(&weightProcessor, [&weightProcessor]() {
                             weightProcessor.resetForRetare();
                         }, Qt::QueuedConnection);
                     });

    // Mark extraction start when flow begins, not at preheat, so the untared-cup check
    // does not fire while the BLE tare command is still in transit.
    QObject::connect(&machineState, &MachineState::shotStarted,
                     [&weightProcessor]() {
                         QMetaObject::invokeMethod(&weightProcessor, [&weightProcessor]() {
                             weightProcessor.markExtractionStart();
                         }, Qt::QueuedConnection);
                     });

    QObject::connect(&machineState, &MachineState::shotEnded,
                     [&weightProcessor]() {
                         QMetaObject::invokeMethod(&weightProcessor, [&weightProcessor]() {
                             weightProcessor.stopExtraction();
                         }, Qt::QueuedConnection);
                     });

    // Retire the shot's zero correction once the shot has been saved. Not on shotEnded:
    // drip is still settling then, and clearing would step the graph and the saved
    // finalWeightG. Posted after the direct-connected onShotEnded above has read the shot.
    // Otherwise every surface reading MachineState::scaleWeight stays skewed, and a manual
    // tare cannot fix it.
    QObject::connect(&timingController, &ShotTimingController::shotProcessingReady,
                     [&weightProcessor]() {
                         QMetaObject::invokeMethod(&weightProcessor, [&weightProcessor]() {
                             weightProcessor.clearPreShotZeroOffset();
                         }, Qt::QueuedConnection);
                     });

    // Release the shot latch on espressoCycleEnded, NOT shotEnded: only
    // espressoCycleEnded pairs with espressoCycleStarted. shotEnded is gated on
    // flow having started, so a cycle aborted during preheat would freeze
    // targetWeight() for the rest of the session. Idempotent.
    //
    // Ordering: release runs BEFORE the save path on every shot, guaranteed by
    // delivery mode, not settling. espressoCycleEnded is emitted SYNCHRONOUSLY
    // (machinestate.cpp:721); shotEnded, which reaches onShotEnded via
    // ShotTimingController::endShot() -> shotProcessingReady, is emitted inside a
    // Qt::QueuedConnection invokeMethod (machinestate.cpp:763-778). SAW settling
    // widens the gap to ~1.4 s but does not establish it: with no SAW trigger,
    // endShot() emits immediately (shottimingcontroller.cpp:197-202).
    //
    // Harmless for the yield snapshot, which survives release. It is why
    // ProfileManager's flow-calibration latch, which does NOT survive, is taken
    // in onShotEnded() rather than cleared here.
    QObject::connect(&machineState, &MachineState::espressoCycleEnded,
                     [&weightProcessor, &mainController, &machineState]() {
                         mainController.profileManager()->releaseShotLatch();
                         // Disarm the SAW worker by the same asymmetry:
                         // stopExtraction hangs off shotEnded and never runs for
                         // a cycle that never flowed. No-op on a normal shot.
                         QMetaObject::invokeMethod(&weightProcessor, [&weightProcessor]() {
                             weightProcessor.endShotCycle();
                         }, Qt::QueuedConnection);
                         // Same asymmetry for the pre-shot zero, retired on
                         // shotProcessingReady: a mid-pour disconnect emits THIS signal
                         // and returns before the queued shotEnded fires
                         // (MachineState::updateFromDevice).
                         //
                         // Guarded on Disconnected: on the normal Ending -> Idle exit this
                         // signal is synchronous while shotEnded is queued, so clearing
                         // here would step the drip samples and the saved finalWeightG.
                         if (machineState.phase() == MachineState::Phase::Disconnected) {
                             QMetaObject::invokeMethod(&weightProcessor, [&weightProcessor]() {
                                 weightProcessor.clearPreShotZeroOffset();
                             }, Qt::QueuedConnection);
                         }
                     });

    // Extend scale-feed-liveness detection to EspressoPreheating (BLE
    // connection-priority backstop, #1093/#1176): the feed dies during preheat on
    // weak radios, ~6 s before extraction, so backoff + reconnect can begin during
    // warm-up. Any other phase clears it (m_active covers extraction separately).
    QObject::connect(&machineState, &MachineState::phaseChanged,
                     [&weightProcessor, &machineState]() {
                         const bool preheating =
                             machineState.phase() == MachineState::Phase::EspressoPreheating;
                         QMetaObject::invokeMethod(&weightProcessor, [&weightProcessor, preheating]() {
                             weightProcessor.setShotCycleActive(preheating);
                         }, Qt::QueuedConnection);
                     });

    // Forward live SAW target changes (the mid-shot SAW adjustment buttons) to the worker.
    // Pre-shot forwarding is harmless: configure() overwrites m_targetWeight at shot start.
    // Ladder writes cannot reach this mid-shot, since targetWeight() answers with the target
    // latched at espressoCycleStarted; MainController::bumpTargetWeight writes MachineState
    // directly, so it still flows.
    QObject::connect(&machineState, &MachineState::targetWeightChanged,
                     [&weightProcessor, &machineState]() {
                         const double w = machineState.targetWeight();
                         QMetaObject::invokeMethod(&weightProcessor, [&weightProcessor, w]() {
                             weightProcessor.setTargetWeight(w);
                         }, Qt::QueuedConnection);
                     });

#ifdef Q_OS_ANDROID
    // GC management: defer Android GC during flowing operations to reduce stop-the-world
    // pause impact on BLE delivery and SAW latency.
    //   - Operation starting: stop the periodic timer and raise the heap utilization
    //     threshold to 0.95 (95% full). No explicit System.gc() — GC near preinfusion
    //     is worse than no GC.
    //   - Returning to Idle/Ready: onFlowingEnded() resets the threshold and runs an
    //     immediate GC; the 15-minute periodic timer restarts, bounding Java heap
    //     growth from BLE GATT callbacks during extended idle.
    // s_inOperation prevents double-calls across sub-phases.

    auto* idleGcTimer = new QTimer();
    idleGcTimer->setSingleShot(false);
    idleGcTimer->setInterval(15 * 60 * 1000);
    QObject::connect(idleGcTimer, &QTimer::timeout, []() {
        QJniObject::callStaticMethod<void>(
            "io/github/kulitorum/decenza_de1/BleHelper",
            "idleGc", "()V");
    });

    QObject::connect(&machineState, &MachineState::phaseChanged,
                     [&machineState, idleGcTimer]() {
        using Phase = MachineState::Phase;
        static bool s_inOperation = false;
        const Phase phase = machineState.phase();

        const bool enteringOp = !s_inOperation && machineState.isOperating();

        const bool exitingOp = s_inOperation && (
            phase == Phase::Idle ||
            phase == Phase::Ready ||
            phase == Phase::Sleep ||
            phase == Phase::Disconnected);

        if (enteringOp) {
            s_inOperation = true;
            idleGcTimer->stop();
            QJniObject::callStaticMethod<void>(
                "io/github/kulitorum/decenza_de1/BleHelper",
                "onFlowingStarted", "()V");
        } else if (exitingOp) {
            s_inOperation = false;
            QJniObject::callStaticMethod<void>(
                "io/github/kulitorum/decenza_de1/BleHelper",
                "onFlowingEnded", "()V");  // runs immediate post-shot GC
            idleGcTimer->start();
        }
    });

    // Run GC at startup: onFlowingEnded() won't fire until the first shot ends.
    QJniObject::callStaticMethod<void>(
        "io/github/kulitorum/decenza_de1/BleHelper",
        "idleGc", "()V");
    idleGcTimer->start();

    // BLE dead-binder recovery (issues #189, #1227; QTBUG-152552): the Java
    // crash handler keeps the app alive and BLEManager emits bleBinderDied().
    // The DE1's dead controller never emits disconnected(), so force it; the
    // reconnect ladder restarts from bleStackRecovered().
    QObject::connect(&bleManager, &BLEManager::bleBinderDied, [&de1Device]() {
        if (de1Device.isConnected() || de1Device.isConnecting()) {
            DIAG_WARN(DE1, "main") << "BLE recovery: forcing DE1 disconnect";
            de1Device.disconnect();
        }
    });
#endif

    checkpoint("WeightProcessor wiring");

    AIManager aiManager(&sharedNetworkManager, &settings);
    mainController.setAiManager(&aiManager);
    // Wired here, not via MainController's fan-out, which ran before the
    // AIManager was attached.
    aiManager.setTranslationManager(&translationManager);

    for (const auto& controls : {ThemeEditorOptions::fontControls(), ThemeEditorOptions::shaderControls()})
        for (const QVariant& control : controls) {
            const QVariantMap row = control.toMap();
            translationManager.registerString(row.value(QStringLiteral("labelKey")).toString(),
                                              row.value(QStringLiteral("label")).toString());
        }

    // Model hints: SettingsAITab.qml builds these keys dynamically
    // (AIManager::modelHintKey), which the QML string scanner cannot see.
    //
    // Cost lines: translateString() only registers a key when it is CALLED, and
    // the app only calls costHintFor() for the model currently selected.
    for (const QString& providerId : aiManager.availableProviders()) {
        const QString hint = aiManager.modelHint(providerId);
        if (!hint.isEmpty())
            translationManager.translateString(aiManager.modelHintKey(providerId), hint);
        for (const QVariant& model : aiManager.availableModels(providerId)) {
            const QString modelId = model.toMap().value("id").toString();
            if (!modelId.isEmpty())
                (void)aiManager.costHint(providerId, modelId);
        }
    }

    // Disconnected if a physical scale is found
    QObject::connect(&flowScale, &ScaleDevice::weightChanged,
                     &mainController, &MainController::onScaleWeightChanged);

    ScreensaverVideoManager screensaverManager(&sharedNetworkManager, &settings, &profileStorage);
#ifdef Q_OS_IOS
    // Restore screen brightness if the app crashed while dimmed
    ios_checkAndRestoreBrightness();
#endif
    checkpoint("ScreensaverVideoManager");

    mainController.shotServer()->setScreensaverVideoManager(&screensaverManager);
    mainController.shotServer()->setAIManager(&aiManager);
    // For media import
    mainController.dataMigration()->setScreensaverVideoManager(&screensaverManager);

    ShotHistoryExporter shotHistoryExporter(&settings, &profileStorage, mainController.shotHistory());

    BatteryManager batteryManager;
    batteryManager.setDE1Device(&de1Device);
    batteryManager.setSettings(&settings);

    mainController.shotServer()->setBatteryManager(&batteryManager);

    MemoryMonitor memoryMonitor;

    WidgetLibrary widgetLibrary(&settings);
    mainController.shotServer()->setWidgetLibrary(&widgetLibrary);

    McpServer mcpServer;
    mcpServer.setDE1Device(&de1Device);
    mcpServer.setMachineState(&machineState);
    mcpServer.setMainController(&mainController);
    mcpServer.setProfileManager(mainController.profileManager());
    mcpServer.setShotHistoryStorage(mainController.shotHistory());
    mcpServer.setBLEManager(&bleManager);
    mcpServer.setSettings(&settings);
    mcpServer.setMemoryMonitor(&memoryMonitor);
    mcpServer.setScreensaverVideoManager(&screensaverManager);
    mcpServer.setTranslationManager(&translationManager);
    mcpServer.setBatteryManager(&batteryManager);
    mainController.shotServer()->setMcpServer(&mcpServer);

    // Remote access: a dedicated tokenized listener (separate from ShotServer)
    // and the embedded Tailscale node, serving the MCP connector for
    // Claude/ChatGPT mobile apps and Remote Web Access. Both default off.
    RemoteAccess remoteAccess;
    remoteAccess.setMcpServer(&mcpServer);
    remoteAccess.setSettings(settings.mcp());
    remoteAccess.setNetworkSettings(settings.network());
    remoteAccess.setWebHost(mainController.shotServer());
    // webUrl() is empty while the server is down (its port taken, say).
    QObject::connect(mainController.shotServer(), &ShotServer::runningChanged,
                     &remoteAccess, &RemoteAccess::webUrlChanged);
    mainController.shotServer()->setRemoteMcpAccess(&remoteAccess);
    // registerAllTools() is deferred until after AccessibilityManager is created (below)

    // Relay client for Pocket app remote control via AWS WebSocket
    RelayClient relayClient(&de1Device, &machineState, &settings);
    mainController.shotServer()->setRelayClient(&relayClient);
    if (!settings.app()->pocketPairingToken().isEmpty() && settings.app()->screenCaptureEnabled()) {
        relayClient.setEnabled(true);
    }

    QObject::connect(settings.app(), &SettingsApp::screenCaptureEnabledChanged, [&relayClient, &settings]() {
        if (settings.app()->screenCaptureEnabled() && !settings.app()->pocketPairingToken().isEmpty()) {
            relayClient.setEnabled(true);
        } else {
            relayClient.setEnabled(false);
        }
    });

#ifdef Q_OS_ANDROID
    // Quiet anything that owns a long-lived QSocketNotifier before Android's
    // PackageInstaller takes over: the system reaps our fds during the handover
    // and Qt's UNIX event dispatcher SIGSEGVs in QSocketNotifier::setEnabled (#865).
    // UpdateChecker and ShotServer emit aboutToDispatchInstall on the main thread,
    // so AutoConnection resolves to Direct and the teardown finishes before the JNI
    // dispatch. Keep both emit sites on the main thread, or it silently goes queued.
    // No restore on cancel. CrashReporter is wired separately below.
    auto quietNetworkForApkInstall = [&mainController, &sharedNetworkManager, &relayClient]() {
        DIAG_DEBUG(APP, "main") << "Quieting network services for APK install handover";
        mainController.shotServer()->stop();
        sharedNetworkManager.clearConnectionCache();
        relayClient.shutdown();
    };
    QObject::connect(mainController.updateChecker(), &UpdateChecker::aboutToDispatchInstall,
                     &mainController, quietNetworkForApkInstall);
#endif

    WeatherManager weatherManager(&sharedNetworkManager);
    weatherManager.setLocationProvider(mainController.locationProvider());

    // DE1 auto-reconnect state — declared early because autoWakeManager and
    // applicationStateChanged lambdas capture these by reference.
    int de1ReconnectAttempt = 0;
    QTimer de1ReconnectTimer;
    de1ReconnectTimer.setSingleShot(true);
    // Tracks "was connected or connecting" for edge-detection in the
    // connectedChanged handler, so startup failures (connecting→failed) also
    // arm the retry timer.
    bool de1WasActive = false;

    AutoWakeManager autoWakeManager(settings.autoWake());
    QObject::connect(&autoWakeManager, &AutoWakeManager::wakeRequested,
                     &de1Device, &DE1Device::wakeUp);
    QObject::connect(&autoWakeManager, &AutoWakeManager::wakeRequested,
                     &mainController, &MainController::autoWakeTriggered);
    QObject::connect(&autoWakeManager, &AutoWakeManager::wakeRequested,
                     [&physicalScale, &bleManager, &settings, &de1Device, &de1ReconnectTimer, &de1ReconnectAttempt]() {
        QStringList did{QStringLiteral("DE1 wake sent")};  // DE1Device::wakeUp, connected above
        if (!de1Device.isConnected() && !de1Device.isConnecting()) {
            de1ReconnectAttempt = 0;
            if (!de1ReconnectTimer.isActive()) {
                de1ReconnectTimer.start(500);
                did << QStringLiteral("DE1 reconnect started");
            } else {
                did << QStringLiteral("DE1 reconnect already running");
            }
        }
        if (physicalScale && physicalScale->isConnected()) {
            physicalScale->wake();
            did << QStringLiteral("scale wake sent");
        } else if (!settings.scaleAddress().isEmpty()) {
            did << QStringLiteral("scale reconnect scheduled");
            // DE1 wake is a foreground trigger, so allow the bounded
            // direct-connect fast-path (default).
            QTimer::singleShot(500, &bleManager, [&bleManager]() {
                bleManager.tryDirectConnectToScale();
            });
        }
        DIAG_DEBUG(AUTOSLEEP, "AutoWakeManager").noquote()
            << "Auto-wake: " + did.join(QStringLiteral(", "));
    });
    autoWakeManager.start();

    // Declared before `engine` so it outlives the bindings that read it (see the
    // LIFETIME note in contextsingletons_qml.h).
    SensorCalibrationController sensorCalibration(&de1Device, &translationManager);
    {
        // The wizard needs the loaded profile's FILENAME (baseProfileName —
        // currentProfileName decorates itself once edited) and its final frame's
        // declared holds, which the user is watching when reading their gauge.
        ProfileManager* pm = mainController.profileManager();
        sensorCalibration.setProfileContextProvider(
            [pm]() -> SensorCalibrationController::ProfileContext {
                SensorCalibrationController::ProfileContext ctx;
                if (!pm) return ctx;
                ctx.filename = pm->baseProfileName();
                const QList<ProfileFrame>& steps = pm->currentProfile().steps();
                if (!steps.isEmpty()) {
                    ctx.holdPressure = steps.last().pressure;
                    ctx.holdTemperature = steps.last().temperature;
                }
                return ctx;
            });
        QObject::connect(pm, &ProfileManager::currentProfileChanged,
                         &sensorCalibration, &SensorCalibrationController::noteProfileChanged);
    }

    DatabaseBackupManager backupManager(&settings, mainController.shotHistory(),
                                       &profileStorage, &screensaverManager);
    mainController.setBackupManager(&backupManager);
    backupManager.setTranslationManager(&translationManager);
    QObject::connect(&backupManager, &DatabaseBackupManager::profilesRestored,
                     mainController.profileManager(), &ProfileManager::refreshProfiles);
    QObject::connect(&backupManager, &DatabaseBackupManager::mediaRestored,
                     &screensaverManager, &ScreensaverVideoManager::reloadPersonalMedia);
    backupManager.start();

    checkpoint("Managers wired");

#ifndef Q_OS_IOS
    // Scanning is opt-in for both the DE1 and the scale — see
    // Settings::usbSerialEnabled for what it does and does not gate.
    const auto applyUsbScanning = [&]() {
        if (settings.usbSerialEnabled()) {
            usbManager.startPolling();
            usbScaleManager.startPolling();
        } else {
            usbManager.stopPolling();
            usbScaleManager.stopPolling();
            // Otherwise "off" reads exactly like "broken" in a submitted log.
            SCALE_INFO_TAGGED("USB Scale",
                QStringLiteral("Scanning disabled (Settings > Connections > Scan for USB "
                               "devices). Hotplug and Scan for Devices still work."));
        }
    };
    // Safe on a never-started manager: finishScanProbe() early-returns with no scan
    // pending, so stopPolling() emits nothing.
    applyUsbScanning();
    QObject::connect(&settings, &Settings::usbSerialEnabledChanged, applyUsbScanning);

    // Outside the setting: an idle receiver costs nothing.
    UsbHotplug::start(&usbScaleManager, &usbManager);
    QObject::connect(&usbScaleManager, &UsbScaleManager::androidDeviceReleased,
                     &usbManager, &USBManager::onPeerReleasedDevice);
    QObject::connect(&usbManager, &USBManager::androidDeviceReleased,
                     &usbScaleManager, &UsbScaleManager::onPeerReleasedDevice);

    // Hotplug only reports devices attached WHILE the app runs, so one plugged in
    // before launch is otherwise invisible until a replug or a Scan. Ungated: the
    // setting bounds a per-tick cost, and this is one hasDevice() per launch.
    // DE1 first, as in UsbHotplug: on the shared id the second waits for the first.
    usbManager.onHotplugEvent();
    usbScaleManager.onHotplugEvent();
    QObject::connect(&app, &QCoreApplication::aboutToQuit, []() { UsbHotplug::stop(); });
#endif

    AccessibilityManager accessibilityManager;
    QObject::connect(mainController.preparation(), &PreparationController::captureDingRequested,
                     &accessibilityManager, &AccessibilityManager::playCaptureDing);
    accessibilityManager.setTranslationManager(&translationManager);

    // Steam-coach voice: speakRequested fires only when the coach's own audio
    // setting is on. announceCoaching bypasses BOTH accessibility voice gates
    // (master switch and ttsEnabled); announce()/routeAnnouncement would re-gate it.
    QObject::connect(mainController.liveSteamCoach(), &LiveSteamCoach::speakRequested,
                     &accessibilityManager, &AccessibilityManager::announceCoaching);

    mcpServer.setAccessibilityManager(&accessibilityManager);
    mcpServer.registerAllTools();
    mcpServer.registerAllResources();
    mcpServer.connectSseNotifications();

    // Start the remote listener now if either route was left enabled.
    remoteAccess.refresh();

    // Sends crash reports to api.decenza.coffee
    CrashReporter crashReporter;

#ifdef Q_OS_ANDROID
    // Drop CrashReporter's private QNAM keepalive sockets before APK install,
    // as quietNetworkForApkInstall above.
    QObject::connect(mainController.updateChecker(), &UpdateChecker::aboutToDispatchInstall,
                     &crashReporter, &CrashReporter::clearConnectionCache);
#endif

    checkpoint("Pre-QML setup done");

    // Declared above `engine` so the device outlives it, though it is wired up
    // further down with the rest of its BLE handling. Destroyed first, its
    // destroyed() reached a live QML binding on BLEManager.refractometerConnected
    // and dispatched a pure virtual on the half-destroyed object — a SIGBUS on
    // quit. The QPointer in BLEManager is only the second line of defence.
    std::unique_ptr<RefractometerDevice> refractometer;

    // The tombstone lookup has none of the crash check's ordering constraint, so
    // it waits until the app object and its Android context exist.
    crashReporter.setPreviousRun(CrashHandler::withAndroidTombstone(previousCrashLog),
                                 previousDebugLogTail);

    // A QML singleton reached through a static raw pointer, which nothing nulls, so the
    // declaration has to outlive the engine. Its setters stay further down, because
    // mainController.shotHistory() is not ready this early.
    FlowCalibrationModel flowCalibrationModel;

    // The stable QML identity for whichever scale is live; callers below re-point it with
    // setTarget(). Declared here for the same lifetime rule.
    ScaleDeviceProxy scaleProxy;
    RefractometerProxy refractometerProxy;
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
    BelkaPortalDevice belkaPortal([] { return new CoreBluetoothScaleBleTransport(); });
#else
    BelkaPortalDevice belkaPortal([] { return new QtScaleBleTransport(); });
#endif
    BelkaPortalForeign::s_singletonInstance = &belkaPortal;
    QObject::connect(mainController.firmwareUpdater(), &FirmwareUpdater::stateChanged,
                     &belkaPortal, [&bleManager, &belkaPortal, updater = mainController.firmwareUpdater()] {
        const auto state = updater->state();
        const bool transferring = state == FirmwareUpdater::State::Erasing
            || state == FirmwareUpdater::State::Uploading || state == FirmwareUpdater::State::Verifying;
        bleManager.setFirmwareUpdateActive(transferring);
        belkaPortal.setFirmwareUpdateActive(transferring);
    });
    connectPortalDiscovery(&bleManager, &belkaPortal);
    PortalController portalController(&belkaPortal, settings.hardware(), &machineState,
                                     &timingController, &shotDataModel);
    mainController.setScaleDeviceProxy(&scaleProxy);

    // Native and browser QML consume the generated Steam and equipment replicas
    // over the same authenticated session socket.
    // Qt resolves a replica acquired from this host to its in-process source
    // (Qt 6.12 qremoteobjectnode.cpp:1525-1542).
    NativeLiveShotGraphSource liveShotGraphSource(shotDataModel, mainController.profileManager(), &machineState);
    // Native graph presentation works even before the optional web listener starts.
    liveShotGraphSource.setIdentity(QString::fromLatin1(decenzaPackageId()),
        QUuid::createUuid().toString(QUuid::WithoutBraces));
    NativeSteamServiceSource steamServiceSource(mainController, settings,
        machineState, de1Device, scaleProxy);
    NativeHostStatusServiceSource hostStatusSource(&weatherManager, &batteryManager);
    NativePreparationServiceSource preparationSource(*mainController.preparation());
    ShotServer* const server = mainController.shotServer();
    QObject::connect(server, &ShotServer::remoteObjectClientOpened,
                     &preparationSource, &NativePreparationServiceSource::openClient);
    QObject::connect(server, &ShotServer::remoteObjectClientClosed,
                     &preparationSource, &NativePreparationServiceSource::closeClient);
    NativeHostSessionServiceSource hostSessionSource(settings, de1Device,
        machineState, mainController, scaleProxy, bleManager,
#ifndef Q_OS_IOS
        &usbScaleManager,
#else
        nullptr,
#endif
        belkaPortal, accessibilityManager);
    NativeMachineControlServiceSource machineControlServiceSource(
        mainController, settings, machineState, de1Device,
        bleManager, batteryManager, scaleProxy);
    machineControlServiceSource.setScreensaverManager(&screensaverManager);
    mainController.shotServer()->setPowerHandler([&machineControlServiceSource](bool wake) {
        if (wake)
            machineControlServiceSource.wakeMachine();
        else
            (void)machineControlServiceSource.sleepMachine();  // REST reports the request, not delivery
    });
    NativeEquipmentServiceSource equipmentServiceSource(
        *mainController.equipmentStorage(), *settings.dye(), mainController.shotHistory());
    equipmentServiceSource.setProfileKbResolver(
        [profiles = mainController.profileManager()](const QString& title) {
            return profiles->kbIdForTitle(title);
        });
    NativeRecipeServiceSource recipeServiceSource(
        *mainController.recipeStorage(), *settings.dye(),
        [&mainController](qint64 id) { mainController.activateRecipe(id); },
        [&mainController] { mainController.deactivateRecipe(); });
    QObject::connect(&mainController, &MainController::recipeActivated,
                     &recipeServiceSource, [&recipeServiceSource](qint64 id, bool success) {
        recipeServiceSource.completeActivation(id, success);
    });
    QObject::connect(&mainController, &MainController::recipeActivationFailed,
                     &recipeServiceSource, [&recipeServiceSource](qint64 id, const QString&, const QString& title) {
        recipeServiceSource.completeActivation(id, false, title);
    });
    NativeBagServiceSource bagServiceSource(*mainController.bagStorage(), *settings.dye());
    NativeProfileServiceSource profileServiceSource(*mainController.profileManager(), *settings.app(),
                                                   settings.calibration());
    NativeCalibrationSource calibrationServiceSource(settings, *mainController.profileManager(),
        machineState, de1Device, steamHealthTracker);
    NativeFlowCalibrationSource flowCalibrationServiceSource(flowCalibrationModel, *settings.calibration());
    NativeSensorCalibrationSource sensorCalibrationServiceSource(sensorCalibration, de1Device);
    NativeHistoryServiceSource historyServiceSource(
        mainController.shotHistory(), settings.network(),
        [&mainController](const QString& requestId, qint64 shotId) {
            mainController.loadShotWithMetadataForRequest(requestId, shotId);
        });
    QObject::connect(&mainController, &MainController::shotMetadataLoadRequestCompleted,
                     &historyServiceSource,
                     [&historyServiceSource](const QString& requestId, qint64 shotId, bool success) {
        historyServiceSource.completeShotLoad(requestId, shotId, success);
    });
    NativeComparisonServiceSource comparisonServiceSource(*mainController.shotHistory());
    ConversationSessionSource conversationSessionSource(aiManager, mainController.shotHistory());
    const QString nativeConversationId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    conversationSessionSource.bindNativeSession(nativeConversationId);
    ConversationSession::setNativeSessionId(nativeConversationId);
    NativeShotReviewActionSource shotReviewActionSource(mainController, settings, bleManager, refractometerProxy);
    shotReviewActionSource.setRemoteAccess(&remoteAccess);
    shotReviewActionSource.openClient(nativeConversationId, true);
    preparationSource.openClient(nativeConversationId);
    QObject::connect(server, &ShotServer::remoteObjectClientOpened,
                     &conversationSessionSource, &ConversationSessionSource::openClient);
    QObject::connect(server, &ShotServer::remoteObjectClientClosed,
                     &conversationSessionSource, &ConversationSessionSource::closeClient);
    QObject::connect(server, &ShotServer::remoteObjectClientOpened, &shotReviewActionSource,
                     [&shotReviewActionSource](const QString& id) { shotReviewActionSource.openClient(id); });
    QObject::connect(server, &ShotServer::remoteObjectClientClosed,
                     &shotReviewActionSource, &NativeShotReviewActionSource::closeClient);
    NativeScreensaverServiceSource screensaverServiceSource(&screensaverManager);
    screensaverServiceSource.openClient(nativeConversationId);
    QObject::connect(server, &ShotServer::remoteObjectClientOpened,
                     &screensaverServiceSource, &NativeScreensaverServiceSource::openClient);
    QObject::connect(server, &ShotServer::remoteObjectClientClosed,
                     &screensaverServiceSource, &NativeScreensaverServiceSource::closeClient);
    NativeLayoutServiceSource layoutServiceSource(*settings.network());
    NativeLibraryServiceSource libraryServiceSource(widgetLibrary, settings);
    NativeThemeManagementSource themeManagementSource(&settings, &screensaverManager);
    themeManagementSource.openClient(nativeConversationId);
    QObject::connect(server, &ShotServer::remoteObjectClientOpened,
                     &themeManagementSource, &NativeThemeManagementSource::openClient);
    QObject::connect(server, &ShotServer::remoteObjectClientClosed,
                     &themeManagementSource, &NativeThemeManagementSource::closeClient);
    NativeSettingsPreferencesSource settingsPreferencesSource(settings);
    settingsPreferencesSource.setAccessibilityManager(&accessibilityManager);
    NativeSettingsConnectionsServiceSource settingsConnectionsSource(
        settings, bleManager, de1Device, scaleProxy, machineState,
#ifndef Q_OS_IOS
        &usbManager, &usbScaleManager,
#else
        nullptr, nullptr,
#endif
        belkaPortal, *mainController.hdsFirmwareUpdate());
    settingsConnectionsSource.setShotHistory(mainController.shotHistory());
    settingsConnectionsSource.setRefractometer(&refractometerProxy);
    mainController.difluidFirmwareUpdate()->setRefractometer(&refractometerProxy);
    settingsConnectionsSource.setDiFluidFirmwareUpdate(mainController.difluidFirmwareUpdate());
    settingsPreferencesSource.setScreensaverManager(&screensaverManager);
    settingsPreferencesSource.setBatteryManager(&batteryManager);
    settingsPreferencesSource.setShotReporter(mainController.shotReporter());
    QObject::connect(&settingsPreferencesSource, &NativeSettingsPreferencesSource::steamSettingsApplyRequested,
                     &mainController, &MainController::applySteamSettings);
    NativeRecipeContextSource recipeContextSource(settings, mainController.shotHistory());
    QObject::connect(&recipeContextSource, &NativeRecipeContextSource::presetApplyRequested,
                     &mainController, [&mainController](const QString& domain) {
        if (domain == QLatin1String("waterVessel")) mainController.applySelectedWaterVessel();
        else if (domain == QLatin1String("flush")) mainController.applyFlushSettings();
    });
    NativeBeanSearchServiceSource beanSearchServiceSource(mainController.bagStorage(),
        mainController.shotHistory()->databasePath());
    NativeBeanUiServiceSource beanUiServiceSource(*mainController.beanbase(), aiManager, settings,
        mainController.visualizerSync(), mainController.bagStorage());
    beanUiServiceSource.setCommunitySettings(mainController.communitySettings());
    beanUiServiceSource.setCommunityApply([&mainController](const QVariantMap& suggestion) {
        mainController.applyCommunitySuggestion(suggestion);
    });
    QObject::connect(&mainController, &MainController::communitySuggestionApplied,
                     &beanUiServiceSource, &NativeBeanUiServiceSource::completeCommunitySuggestion);
    NativeMaintenanceServiceSource maintenanceServiceSource(mainController, de1Device,
        machineState, *mainController.profileManager());
    NativeShotUploadServiceSource shotUploadServiceSource(settings, *mainController.visualizer(),
        *mainController.decentAccount(), *mainController.visualizerImporter(), *mainController.shotUploads());
    NativeMqttServiceSource mqttServiceSource(settings, *mainController.mqttClient(), *server);
    NativeUpdateServiceSource updateServiceSource(mainController.updateChecker(), *mainController.firmwareUpdater(),
        settings.app(), de1Device, [&mainController] { mainController.checkForSoftwareUpdates(true); });
    NativeGlobalSupportServiceSource globalSupportSource(crashReporter, mainController, *mainController.profileManager(), mcpServer);
    NativeShotServerSettingsSource shotServerSettingsSource(settings, *mainController.shotServer(), mainController, remoteAccess);
    NativeVisualizerProfileImportServiceSource visualizerProfileImportSource(mainController.visualizerImporter());
    NativeBackupServiceSource backupServiceSource(&backupManager, settings.app());
    FullBackupRestore fullBackupRestore(&settings, mainController.shotHistory(), &profileStorage,
                                       &screensaverManager, &aiManager, &translationManager);
    mainController.dataMigration()->setFullBackupRestore(&fullBackupRestore);
    fullBackupRestore.setRestoreAllowed([&backupManager, &machineState] {
        return !backupManager.isBackupInProgress() && !backupManager.isRestoreInProgress()
            && !machineState.isOperating();
    });
    backupServiceSource.setFullBackupRestore(&fullBackupRestore);
    QObject::connect(&fullBackupRestore, &FullBackupRestore::profilesRestored,
                     mainController.profileManager(), &ProfileManager::refreshProfiles);
    QObject::connect(&fullBackupRestore, &FullBackupRestore::mediaRestored,
                     &screensaverManager, &ScreensaverVideoManager::reloadPersonalMedia);
    backupServiceSource.setRestoreAllowed([&machineState] { return !machineState.isOperating(); });
    backupServiceSource.openClient(nativeConversationId);
    QObject::connect(server, &ShotServer::remoteObjectClientOpened,
                     &backupServiceSource, &NativeBackupServiceSource::openClient);
    QObject::connect(server, &ShotServer::remoteObjectClientClosed,
                     &backupServiceSource, &NativeBackupServiceSource::closeClient);
    NativeDataMigrationServiceSource dataMigrationServiceSource(*mainController.dataMigration());
    NativeImportServiceSource importServiceSource(mainController.shotImporter(), mainController.profileImporter(), mainController.shotHistory());
    screensaverServiceSource.setImportService(&importServiceSource);
    const TakeCompletedTransfer takeTransfer = [imports = QPointer<NativeImportServiceSource>(&importServiceSource)](
            const QString& transferId, const QString& kind) -> std::unique_ptr<QTemporaryDir> {
        if (!imports) return {};
        return imports->takeCompletedTransfer(transferId, kind);
    };
    beanUiServiceSource.setTakeTransfer(takeTransfer);
    layoutServiceSource.setTakeTransfer(takeTransfer);
    backupServiceSource.setImportService(&importServiceSource);
    updateServiceSource.setImportService(&importServiceSource);
    updateServiceSource.setInstallAllowed([&machineState] { return !machineState.isOperating(); });
    NativeProfileImportServiceSource profileImportSource(*mainController.profileImporter(), &importServiceSource);
    NativeDebugConversionServiceSource debugConversionServiceSource(*mainController.profileConverter(), &importServiceSource);
    NativeAISettingsSource aiSettingsSource(settings, aiManager, remoteAccess, mcpServer, *server);
    settingsPreferencesSource.setAIManager(&aiManager);
    NativeLanguageServiceSource languageServiceSource(&translationManager);
    languageServiceSource.setImportService(&importServiceSource);
    languageServiceSource.setFileOperationAllowed([&machineState] { return !machineState.isOperating(); });
    NativeSystemLogServiceSource systemLogServiceSource(WebDebugLogger::instance());
    systemLogServiceSource.setMemorySummaryProvider([&memoryMonitor] { return memoryMonitor.toSummaryString(); });
    systemLogServiceSource.setMemorySnapshotProvider([&memoryMonitor] {
        QVariantMap snapshot = memoryMonitor.toJson().toVariantMap();
        snapshot.insert(QStringLiteral("summary"), memoryMonitor.toSummaryString());
        snapshot.insert(QStringLiteral("instrumentedBuild"), memoryMonitor.instrumentedBuild());
        return snapshot;
    });
    systemLogServiceSource.openClient(nativeConversationId);
    QObject::connect(server, &ShotServer::remoteObjectClientOpened,
                     &systemLogServiceSource, &NativeSystemLogServiceSource::openClient);
    QObject::connect(server, &ShotServer::remoteObjectClientClosed,
                     &systemLogServiceSource, &NativeSystemLogServiceSource::closeClient);
#ifdef DECENZA_SIMULATOR
    NativeGHCSimulatorServiceSource ghcServiceSource(de1Device, nullptr);
#endif
    QRemoteObjectHost sharedServiceHost;
    sharedServiceHost.setProperty("decenzaClientId", nativeConversationId);
    if (!sharedServiceHost.setHostUrl(QUrl(QStringLiteral("decenza-service:///session")),
                                    QRemoteObjectHost::AllowExternalRegistration)
        || !sharedServiceHost.enableRemoting<HostStatusStateSourceAPI>(&hostStatusSource)
        || !sharedServiceHost.enableRemoting<PreparationServiceStateSourceAPI>(&preparationSource)
        || !sharedServiceHost.enableRemoting<HostSessionStateSourceAPI>(&hostSessionSource)
        || !sharedServiceHost.enableRemoting<MachineControlStateSourceAPI>(&machineControlServiceSource)
        || !sharedServiceHost.enableRemoting<LiveShotGraphStateSourceAPI>(&liveShotGraphSource)
        || !sharedServiceHost.enableRemoting<SteamStateSourceAPI>(&steamServiceSource)
        || !sharedServiceHost.enableRemoting<EquipmentStateSourceAPI>(&equipmentServiceSource)
        || !sharedServiceHost.enableRemoting<RecipeStateSourceAPI>(&recipeServiceSource)
        || !sharedServiceHost.enableRemoting<BagStateSourceAPI>(&bagServiceSource)
        || !sharedServiceHost.enableRemoting<ProfileStateSourceAPI>(&profileServiceSource)
        || !sharedServiceHost.enableRemoting<CalibrationStateSourceAPI>(&calibrationServiceSource)
        || !sharedServiceHost.enableRemoting<FlowCalibrationStateSourceAPI>(&flowCalibrationServiceSource)
        || !sharedServiceHost.enableRemoting<SensorCalibrationStateSourceAPI>(&sensorCalibrationServiceSource)
        || !sharedServiceHost.enableRemoting<HistoryStateSourceAPI>(&historyServiceSource)
        || !sharedServiceHost.enableRemoting<ScreensaverStateSourceAPI>(&screensaverServiceSource)
        || !sharedServiceHost.enableRemoting<LayoutStateSourceAPI>(&layoutServiceSource)
        || !sharedServiceHost.enableRemoting<LibraryStateSourceAPI>(&libraryServiceSource)
        || !sharedServiceHost.enableRemoting<ThemeManagementStateSourceAPI>(&themeManagementSource)
        || !sharedServiceHost.enableRemoting<SettingsPreferencesStateSourceAPI>(&settingsPreferencesSource)
        || !sharedServiceHost.enableRemoting<ConnectionsStateSourceAPI>(&settingsConnectionsSource)
        || !sharedServiceHost.enableRemoting<MaintenanceStateSourceAPI>(&maintenanceServiceSource)
        || !sharedServiceHost.enableRemoting<ShotUploadStateSourceAPI>(&shotUploadServiceSource)
        || !sharedServiceHost.enableRemoting<MqttStateSourceAPI>(&mqttServiceSource)
        || !sharedServiceHost.enableRemoting<BackupStateSourceAPI>(&backupServiceSource)
        || !sharedServiceHost.enableRemoting<DataMigrationStateSourceAPI>(&dataMigrationServiceSource)
        || !sharedServiceHost.enableRemoting<ImportStateSourceAPI>(&importServiceSource)
        || !sharedServiceHost.enableRemoting<DebugConversionStateSourceAPI>(&debugConversionServiceSource)
        || !sharedServiceHost.enableRemoting<GlobalSupportStateSourceAPI>(&globalSupportSource)
#ifdef DECENZA_SIMULATOR
        || !sharedServiceHost.enableRemoting<GHCSimulatorStateSourceAPI>(&ghcServiceSource)
#endif
        || !sharedServiceHost.enableRemoting<ShotServerSettingsStateSourceAPI>(&shotServerSettingsSource)
        || !sharedServiceHost.enableRemoting<ProfileImportStateSourceAPI>(&profileImportSource)
        || !sharedServiceHost.enableRemoting<VisualizerProfileImportStateSourceAPI>(&visualizerProfileImportSource)
        || !sharedServiceHost.enableRemoting<AISettingsStateSourceAPI>(&aiSettingsSource)
        || !sharedServiceHost.enableRemoting<UpdateStateSourceAPI>(&updateServiceSource)
        || !sharedServiceHost.enableRemoting<LanguageStateSourceAPI>(&languageServiceSource)
        || !sharedServiceHost.enableRemoting<SystemLogStateSourceAPI>(&systemLogServiceSource)
        || !sharedServiceHost.enableRemoting<ComparisonStateSourceAPI>(&comparisonServiceSource)
        || !sharedServiceHost.enableRemoting<ConversationSessionStateSourceAPI>(&conversationSessionSource)
        || !sharedServiceHost.enableRemoting<ShotReviewActionStateSourceAPI>(&shotReviewActionSource)
        || !sharedServiceHost.enableRemoting<RecipeContextStateSourceAPI>(&recipeContextSource)
        || !sharedServiceHost.enableRemoting<BeanSearchStateSourceAPI>(&beanSearchServiceSource)
        || !sharedServiceHost.enableRemoting<BeanUiStateSourceAPI>(&beanUiServiceSource))
        return 1;
    RemoteService::setPublishedNode(&sharedServiceHost);
    HostSessionService::setAppearancePublisher(
        [source = QPointer<NativeHostSessionServiceSource>(&hostSessionSource)](const QVariantMap& appearance) {
            if (source) source->setAppearance(appearance);
        });
    ScreensaverService::setLocalManager(&screensaverManager);
    ScreensaverService::setLocalMemoryMonitor(&memoryMonitor);
    const auto wakeScreensaverScale = [&physicalScale, &bleManager]() {
        if (physicalScale && physicalScale->isConnected())
            physicalScale->wake();
        else
            bleManager.tryDirectConnectToScale();
    };
    ScreensaverService::setLocalWakeScaleCallback(wakeScreensaverScale);
    LibraryService::setPublishedLocalLibrary(&widgetLibrary);
    server->setHostSessionSource(&hostSessionSource);
    server->setRemoteObjectHost(&sharedServiceHost);
    const auto updateServiceIdentity = [&steamServiceSource, &liveShotGraphSource, server] {
        if (!server->sessionHostId().isEmpty())
            liveShotGraphSource.setIdentity(QString::fromLatin1(decenzaPackageId()), server->sessionHostId());
        steamServiceSource.setIdentity(QString::fromLatin1(decenzaPackageId()), server->sessionHostId());
    };
    QObject::connect(server, &ShotServer::runningChanged,
                     &steamServiceSource, updateServiceIdentity);
    updateServiceIdentity();

    // Declared above the engine for the same rule; setDE1Device()/setDE1Simulator() stay
    // further down, where the simulator exists.
#if (defined(Q_OS_WIN) || defined(Q_OS_MACOS)) && defined(QT_DEBUG) && defined(DECENZA_SIMULATOR)
    GHCSimulator ghcSimulator;
#endif

#ifdef DECENZA_QML_PROFILING_PORT
    // QML-profiling build only (android-release.yml qml_profiling). Must precede the engine:
    // the server serves engines created after it starts (qqmldebug.cpp:167-174). Localhost
    // only — reach it with `adb forward tcp:3768 tcp:3768`.
    QQmlDebuggingEnabler::setServices(QQmlDebuggingEnabler::profilerServices());
    if (QQmlDebuggingEnabler::startTcpDebugServer(DECENZA_QML_PROFILING_PORT,
            QQmlDebuggingEnabler::DoNotWaitForClient, QStringLiteral("127.0.0.1")))
        DIAG_WARN(APP, "main") << "QML profiling build: debug server listening on 127.0.0.1:"
                               << DECENZA_QML_PROFILING_PORT;
    else
        DIAG_WARN(APP, "main") << "QML profiling build: debug server failed to start on port"
                               << DECENZA_QML_PROFILING_PORT;
#endif

    QQmlApplicationEngine engine;
    checkpoint("QML engine created");

    // Both signals: DE1Device emits connectingChanged alone when an attempt
    // STARTS and both when one ends. isConnecting() clears only after
    // every notification subscription is confirmed.
    const auto noteDe1Connecting = [&de1Device, &bleManager]() {
        bleManager.noteDe1Connecting(de1Device.isConnecting(), de1Device.isConnected());
    };
    QObject::connect(&de1Device, &DE1Device::connectingChanged, &bleManager, noteDe1Connecting);
    QObject::connect(&de1Device, &DE1Device::connectedChanged, &bleManager, noteDe1Connecting);

    QObject::connect(&bleManager, &BLEManager::de1Discovered,
                     &de1Device, [&de1Device, &bleManager, &physicalScale, &settings
#ifndef Q_OS_IOS
                     , &usbManager
#endif
                     ](const QBluetoothDeviceInfo& device) {
#ifndef Q_OS_IOS
        if (usbManager.isDe1Connected()) {
            bleManager.de1Debug(QStringLiteral("de1Discovered: skipping BLE connect - USB already "
                                               "connected"), QStringLiteral("main"));
            return;
        }
#endif
        if (!de1Device.isConnected() && !de1Device.isConnecting()) {
            de1Device.connectToDevice(device);

            // Save DE1 address for direct wake on next startup
            QString identifier = getDeviceIdentifier(device);
            settings.setMachineAddress(identifier);
            bleManager.setSavedDE1Address(identifier, device.name());

            bool lookingForScale = bleManager.hasSavedScale() || bleManager.isScanningForScales();
            if (!lookingForScale || (physicalScale && physicalScale->isConnected())) {
                bleManager.stopScan();
            }
        }
    });

#ifndef Q_OS_IOS
    QObject::connect(&usbManager, &USBManager::de1Discovered,
        [&de1Device, &bleManager](SerialTransport* transport) {
            if (de1Device.isConnected()) {
                de1Device.disconnect();
            }
            bleManager.stopScan();
            de1Device.setTransport(transport);
        });

    QObject::connect(&usbManager, &USBManager::de1Lost,
        [&de1Device, &bleManager]() {
            de1Device.disconnect();
            bleManager.startScan();
        });
#endif

    // Scale auto-reconnect after disconnect: backoff ramp 5s → 30s → 60s, then
    // the 60s tail repeats forever (matches de1app). Each retry runs a ~15s scan,
    // so a scale powered back on hours later is picked up within a cycle (#1207).
    int scaleReconnectAttempt = 0;
    bool scaleHunting = false;   // last cadence logged; cleared by a ramp restart
    QTimer scaleReconnectTimer;
    scaleReconnectTimer.setSingleShot(true);
    const std::vector<int> reconnectDelays = {5000, 30000, 60000};
    // The scale and refractometer ladders walk the ramp, then hold on its last step.
    const auto reconnectDelayMs = [&reconnectDelays](int attempt) {
        return reconnectDelays[std::min<std::size_t>(attempt, reconnectDelays.size() - 1)];
    };

    // Whether the ladder keeps running under the screensaver: with keepScaleOn,
    // for the ramp's first scans only. The tablet's stack drops a still-on Skale
    // mid-sleep, and left unconnected it powers off before anyone wakes the
    // screen; past the ramp it pauses, which bounds the scanning #1976 traced
    // DE1 write failures to. Not for a WiFi scale: a socket it opened would stay
    // open all night, bypassing the close-and-check-in the DE1-sleep handler
    // gives WiFi.
    const auto scaleRampRunsUnderScreensaver =
        [&settings, &scaleReconnectAttempt, &reconnectDelays]() {
            return settings.keepScaleOn()
                && !scaleAddressIsWifi(settings.scaleAddress())
                && scaleReconnectAttempt < static_cast<int>(reconnectDelays.size());
        };

    // Do not add a slow tier: a scale woken after the crossing stayed unconnected
    // through a pour that read 0 g (#2058). Outside an operation a failed attempt
    // starts the next immediately (the hunt, in scaleRetryNeeded), so the 30 s/60 s
    // gaps apply only mid-operation. With Auto-Sleep off, a scale left switched off
    // is scanned for all session: the accepted cost.
    //
    // Do not gate a ramp restart on the timer being idle: it is single-shot and
    // re-armed every tick, so it is always active while the ladder runs.

    // Set by a deliberate DE1-sleep disconnect (keepScaleOn=false, or a WiFi
    // scale with keepScaleOn) to hold every reconnect path until the DE1 wakes.
    // Also cleared by app resume, a user scale change (disconnectScaleRequested)
    // and any successful connect.
    bool scaleAutoReconnectSuppressed = false;

    // Set when disableLcd() was called on a BT scale during DE1 sleep (BT
    // keepScaleOn=true only — WiFi's onConnected sends "display on" itself) and
    // cleared by any wake(): the phaseChanged wake handler, or connectedChanged
    // when a BT scale reconnects post-wake. Independent from
    // scaleAutoReconnectSuppressed, which app-resume and user scans clear.
    bool scaleLcdRestorePending = false;

    // DE1-phase tracking flags, declared here so the disconnectScaleRequested
    // handler can clear them (owned by the "Manage scale power state…" block).
    //   de1EverAwake: suppress Sleep reaction on initial connect (the DE1's
    //     default BLE state is Sleep, before the real state arrives).
    //   wasInSleep: wake actions fire on the first non-Sleep transition (the DE1
    //     typically wakes into Heating or Ready, not Idle).
    bool de1EverAwake = false;
    bool wasInSleep = false;

    // R2 refractometer auto-reconnect: shares the scale's reconnectDelays, but is
    // armed only during the post-shot review page's "hunt" (the R2 only captures
    // TDS/EY there). The isRefractometerHunt() guard in its handler is a backstop.
    int refractometerReconnectAttempt = 0;
    QTimer refractometerReconnectTimer;
    refractometerReconnectTimer.setSingleShot(true);

    // Lifetime guard for the signal handlers below that capture main()'s locals
    // by reference. Everything declared after `engine` is destroyed BEFORE it,
    // while the senders (app, bleManager, machineState, screensaverManager, the
    // scale) outlive the locals their handlers write to.
    //
    // ~QQmlApplicationEngine re-enters C++ setters (BLEManager::setRefractometerHunt)
    // and the emission assigned to an already-destroyed stack int — an ASan
    // use-after-scope abort on quit.
    //
    // As each connection's context object, Qt severs them all when it dies. The
    // explicit reset() after app.exec() must not be dropped: this unique_ptr's own
    // destructor would be too late for anything declared below it. Handlers whose
    // sender IS one of these locals (the reconnect timers) need no guard.
    auto handlerScope = std::make_unique<QObject>();

    QObject::connect(&scaleReconnectTimer, &QTimer::timeout,
                     [&bleManager, &settings, &scaleReconnectAttempt, &scaleReconnectTimer,
                      &reconnectDelays, &screensaverManager, scaleRampRunsUnderScreensaver,
                      reconnectDelayMs]() {
        // Backstop: a scan in flight at screensaver entry re-armed the timer on
        // failure and scanned all night (#1976). The screensaver-exit handler
        // restarts the ramp.
        if (screensaverManager.screensaverActive() && !scaleRampRunsUnderScreensaver()) {
            bleManager.scaleInfo(QStringLiteral(
                "Scale reconnect paused until the screensaver closes"), QStringLiteral("main"));
            return;
        }
        if (settings.scaleAddress().isEmpty()) {
            // Single-shot timer: this return ends the ladder for good, so it is
            // logged above DEBUG.
            bleManager.scaleInfo(QStringLiteral(
                "Scale reconnect: no saved scale address, stopping retries"),
                QStringLiteral("main"));
            return;
        }
        // Re-arming for an undialable address would spin forever, and
        // resetScaleConnectionState() would stop the BLE connection timer each tick.
        if (!scaleAddressIsLadderDialable(settings.scaleAddress())) {
            bleManager.scaleInfo(QStringLiteral(
                "Scale reconnect: saved scale is not dialable by this ladder "
                "(USB is handled by UsbScaleManager; sim: is the simulator's "
                "synthetic entry) — stopping retries"), QStringLiteral("main"));
            return;
        }
        // The bounded ramp changes retry spacing. On the endless tail, shared
        // connection-failure suppression retains changes and the episode count.
        if (scaleReconnectAttempt < static_cast<int>(reconnectDelays.size())) {
            bleManager.scaleInfo(QStringLiteral("Auto-reconnect attempt %1")
                .arg(scaleReconnectAttempt + 1), QStringLiteral("main"));
        }
        bleManager.resetScaleConnectionState();
        // Background reconnect: scan only, never a parked direct-connect. A
        // direct connectToDevice() to an absent scale holds the Android BLE
        // stack in Connecting for ~30s every cycle and starves the DE1 link
        // (issue #1303). The saved scale auto-connects when seen in a scan.
        bleManager.tryDirectConnectToScale(/*allowDirectConnect=*/false);
        scaleReconnectAttempt++;
        // Stops when the scale connects, the user forgets it, or the user scans
        // for a different scale.
        scaleReconnectTimer.start(reconnectDelayMs(scaleReconnectAttempt));
    });

    // Arm the scale retry timer when a startup direct-connect attempt times out
    // (scale asleep / not advertising, 20 s); same root cause as the DE1 reconnect
    // bug fixed in a0bade6f. flowScaleFallback fires at most once per session
    // (m_flowScaleFallbackEmitted, which resetScaleConnectionState() deliberately
    // does not reset); the retry loop above handles later timeouts.
    QObject::connect(&bleManager, &BLEManager::flowScaleFallback, handlerScope.get(),
                     [&settings, &bleManager, &scaleReconnectTimer, &scaleReconnectAttempt,
                      &reconnectDelays, &scaleAutoReconnectSuppressed]() {
        if (settings.scaleAddress().isEmpty()) {
            DIAG_DEBUG(SCALE, "main") << "Scale reconnect (startup): no saved address, skipping";
            return;
        }
        if (!scaleAddressIsLadderDialable(settings.scaleAddress())) {
            return;
        }
        if (scaleAutoReconnectSuppressed) {
            DIAG_DEBUG(SCALE, "main") << "Scale reconnect (startup): suppressed (deliberate DE1-sleep disconnect), skipping";
            return;
        }
        if (scaleReconnectTimer.isActive()) {
            DIAG_DEBUG(SCALE, "main") << "Scale reconnect (startup): timer already active, skipping";
            return;
        }
        scaleReconnectAttempt = 0;
        scaleReconnectTimer.start(reconnectDelays[0]);
        bleManager.scaleInfo(QStringLiteral("Scheduling reconnect in %1 s (startup failure)")
                                 .arg(reconnectDelays[0] / 1000),
                             QStringLiteral("main"));
    });

    // Re-arm the scale reconnect when the simulated scale is switched OFF:
    // setScaleSimulated(true) stopped the connection timer and dropped the physical
    // scale. Mirrors the R2 disabledChanged re-arm further down.
    QObject::connect(&bleManager, &BLEManager::scaleSimulatedChanged,
                     handlerScope.get(), [&bleManager, &settings, &scaleReconnectTimer,
                                   &scaleReconnectAttempt, &reconnectDelays,
                                   &scaleAutoReconnectSuppressed]() {
        if (bleManager.isScaleSimulated())
            return;  // rising edge — the teardown in setScaleSimulated is correct
        // Armed against "sim:", the ladder ends in a "No Scale Found" dialog every 60 s.
        if (!scaleAddressIsLadderDialable(settings.scaleAddress())
            || scaleAutoReconnectSuppressed
            || scaleReconnectTimer.isActive())
            return;
        scaleReconnectAttempt = 0;
        scaleReconnectTimer.start(reconnectDelays[0]);
        bleManager.scaleInfo(
            QStringLiteral("Simulated scale switched off — resuming reconnect in %1 s")
                .arg(reconnectDelays[0] / 1000),
            QStringLiteral("main"));
    });

    // Re-arm the reconnect ladder on EVERY scale-connection failure. flowScaleFallback
    // fires once per cycle, but the WiFi→BLE-fallback path's scale-type change stops
    // scaleReconnectTimer (see "Reconnect stopped (scale type changed)" below).
    // No re-arm while the screensaver is up (past the keepScaleOn ramp); its exit
    // restarts the ramp.
    QObject::connect(&bleManager, &BLEManager::scaleRetryNeeded, handlerScope.get(),
                     [&settings, &bleManager, &scaleReconnectTimer,
                      &reconnectDelays, &scaleAutoReconnectSuppressed, &screensaverManager,
                      &machineState, &scaleHunting, scaleRampRunsUnderScreensaver]() {
        if (!scaleAddressIsLadderDialable(settings.scaleAddress())) return;
        if (scaleAutoReconnectSuppressed) return;
        // Hunt: outside an operation the next attempt starts as this one fails.
        // Mid-operation the spaced ramp stands, sparing the DE1 link. Suspended,
        // not merely inactive: a desktop app is inactive whenever another window
        // has focus. Both emit sites sit behind the 20 s attempt timeout
        // (BLEManager::onScaleConnectionTimeout), which keeps the chain from spinning.
        const bool hunt = !machineState.isOperating() && !screensaverManager.screensaverActive()
            && bleManager.isBluetoothAvailable()
            && QGuiApplication::applicationState() != Qt::ApplicationSuspended;
        // INFO on the edge: a submitted log has to show which cadence was running.
        if (hunt != scaleHunting) {
            scaleHunting = hunt;
            bleManager.scaleInfo(hunt
                ? QStringLiteral("Scale not found — scanning back-to-back while the machine is idle")
                : QStringLiteral("Scale not found — retries spaced (operation running, app in "
                                 "background or Bluetooth off)"),
                QStringLiteral("main"));
        }
        if (scaleReconnectTimer.isActive()) {
            if (hunt)
                scaleReconnectTimer.start(0);
            return;
        }
        // A scan that was in flight when the screensaver started ends here.
        if (screensaverManager.screensaverActive() && !scaleRampRunsUnderScreensaver()) {
            bleManager.scaleInfo(QStringLiteral("Scale not found; reconnect paused until the "
                                                "screensaver closes"),
                                 QStringLiteral("main"));
            return;
        }
        if (hunt) {
            scaleReconnectTimer.start(0);
            return;
        }
        scaleReconnectTimer.start(reconnectDelays.back());
        bleManager.scaleInfo(QStringLiteral("Scheduling reconnect in %1 s (retry after failure)")
                                 .arg(reconnectDelays.back() / 1000),
                             QStringLiteral("main"));
    });

    // Every "a scale might be here now" event restarts the ladder through here, so
    // the gates live in one place. Callers that mean "the user is back" clear
    // scaleAutoReconnectSuppressed before calling.
    QObject::connect(&bleManager, &BLEManager::scaleReconnectRampRestartRequested,
                     handlerScope.get(),
                     [&settings, &physicalScale, &bleManager, &scaleReconnectTimer,
                      &scaleReconnectAttempt, &reconnectDelays, &scaleHunting,
                      &scaleAutoReconnectSuppressed](const QString& reason,
                                                     int firstDelayMs) {
        if (physicalScale && physicalScale->isConnected()) return;
        if (!scaleAddressIsLadderDialable(settings.scaleAddress())) return;
        if (scaleAutoReconnectSuppressed) {
            // DEBUG: the screensaver usually closes BECAUSE the DE1 woke, a few
            // ms before the wake handler clears the hold and logs the restart.
            DIAG_DEBUG(SCALE, "main") << reason << "- scale reconnect held until the DE1 wakes";
            return;
        }
        const int delayMs = firstDelayMs >= 0 ? firstDelayMs : reconnectDelays[0];
        scaleReconnectAttempt = 0;
        scaleHunting = false;
        scaleReconnectTimer.start(delayMs);
        bleManager.scaleInfo(QStringLiteral("%1 — restarting scale reconnect ramp, first retry in %2 ms")
                                 .arg(reason).arg(delayMs),
                             QStringLiteral("main"));
    });

    // === Proactive switch-back to the WiFi primary scale ===
    // BLEManager::probeWifiPrimaryReachable is a WebSocket HDS-identity
    // probe against ws://<cached-ip>/snapshot (valid HDS frame within ~3.5 s) that
    // never touches the live BLE link. A bare TCP-open on port 80 false-positived
    // against any LAN device and caused the WiFi↔BLE thrash in #1281.
    QTimer wifiPreferTimer;
    constexpr int kWifiPreferIntervalMs = 30000;

    auto onWifiBackupAndIdle = [&settings, &physicalScale, &machineState]() -> bool {
        if (!scaleAddressIsWifi(settings.scaleAddress()))
            return false;
        if (!physicalScale || !physicalScale->isConnected())
            return false;                                  // nothing connected → reconnect machinery owns it
        if (physicalScale->type() == ScaleTypeIds::scaleTypeId(ScaleType::DecentScaleWifi))
            return false;
        switch (machineState.phase()) {
        case MachineState::Phase::Disconnected:
        case MachineState::Phase::Sleep:
        case MachineState::Phase::Idle:
        case MachineState::Phase::Ready:
            return true;
        default:
            return false;
        }
    };

    QObject::connect(&wifiPreferTimer, &QTimer::timeout,
                     [&settings, &bleManager, onWifiBackupAndIdle]() {
        if (!onWifiBackupAndIdle()) return;
        const QString hostname = settings.scaleAddress().mid(QStringLiteral("wifi:").size());
        const QString cachedIp = settings.network()->wifiScaleIp(hostname);
        if (cachedIp.isEmpty()) return;  // no cheap probe target (mDNS is unreliable here) — skip this cycle
        bleManager.probeWifiPrimaryReachable(cachedIp);
    });
    wifiPreferTimer.start(kWifiPreferIntervalMs);

    QObject::connect(&bleManager, &BLEManager::wifiPrimaryReachable,
                     [&bleManager, onWifiBackupAndIdle](bool reachable) {
        if (!reachable) return;
        // Re-validate: up to ~3 s elapsed during the probe, so state may have
        // changed (a shot started, the user picked a scale, WiFi already back…).
        if (!onWifiBackupAndIdle()) return;
        bleManager.switchToWifiPrimary();
    });

    // DE1 auto-reconnect after disconnect. de1app on Android retries essentially
    // forever (99999999 attempts). Backoff: 5s, 30s, then 60s for the first 12
    // attempts (≈ 10.5 min), then a slow retry indefinitely.
    //
    // Never give up permanently (#1309): stopping after 12 attempts left a DE1
    // unreachable for ~22h in a real log. The slow retry costs one connect per
    // 5 min, reconnects a DE1 powered off for >10 min, and keeps the
    // BLE-stack-wedge detector fed.
    constexpr int kDE1MaxReconnectAttempts = 12;     // 5s + 30s + 10*60s = ~10.5 min of fast retries
    constexpr int kDE1SlowReconnectMs = 5 * 60 * 1000;  // then every 5 min, forever
    // The wait after a failed attempt. The 5 s before the first is set by connectedChanged.
    const auto de1RetryDelayMs = [](int attempt) {
        if (attempt >= kDE1MaxReconnectAttempts)
            return kDE1SlowReconnectMs;
        return attempt == 1 ? 30000 : 60000;
    };

    QObject::connect(&de1ReconnectTimer, &QTimer::timeout,
                     [&bleManager, &de1Device, &settings, &de1ReconnectAttempt, &de1ReconnectTimer,
                      de1RetryDelayMs]() {
        if (settings.machineAddress().isEmpty()) {
            // Single-shot timer: this return ends the ladder for good.
            bleManager.de1Info(QStringLiteral(
                "DE1 reconnect: no saved DE1 address, stopping retries"),
                QStringLiteral("main"));
            return;
        }
        if (de1Device.isConnected() || de1Device.isConnecting()) {
            bleManager.de1Info(QStringLiteral(
                "DE1 reconnect: already connected/connecting, stopping retries"),
                QStringLiteral("main"));
            return;
        }
        // Clamp the counter at the cap; justHitCap is true only on the tick that
        // reaches it, since the counter stops moving once capped.
        const bool justHitCap = de1ReconnectAttempt < kDE1MaxReconnectAttempts
                                 && ++de1ReconnectAttempt == kDE1MaxReconnectAttempts;
        bleManager.de1Debug(QStringLiteral("DE1 reconnect: attempt %1 of %2")
                                 .arg(de1ReconnectAttempt).arg(kDE1MaxReconnectAttempts),
                             QStringLiteral("main"));
        bleManager.tryDirectConnectToDE1();

        if (justHitCap) {
            // Announce the one crossing, not every slow cycle. WARN, or a machine
            // gone for 10+ minutes reads as a ladder that silently died.
            bleManager.de1Warn(QStringLiteral(
                "DE1 still absent after %1 attempts — slowing retries to every %2 min")
                    .arg(de1ReconnectAttempt).arg(kDE1SlowReconnectMs / 60000),
                QStringLiteral("main"));
        }
        de1ReconnectTimer.start(de1RetryDelayMs(de1ReconnectAttempt));
    });

    // Mark an attempt as active so a failure before connected still arms the
    // retry timer in connectedChanged.
    QObject::connect(&de1Device, &DE1Device::connectingChanged,
                     [&de1Device, &de1WasActive]() {
        if (de1Device.isConnecting()) de1WasActive = true;
    });

    // Feed DE1 controller faults to the BLE-stack-wedge detector (#1309), separate
    // from the scale-transport wiring below, which exists only with a BLE scale.
    QObject::connect(&de1Device, &DE1Device::de1LinkFault,
                     &bleManager, &BLEManager::onDe1LinkFault);

    // Surface DE1 BLE errors to the UI. onDe1Error debounces so the reconnect
    // ladder doesn't re-pop the same dialog. (#1309)
    QObject::connect(&de1Device, &DE1Device::errorOccurred,
                     &bleManager, &BLEManager::onDe1Error);

    // After an adapter power-cycle clears a wedged stack, restart the DE1 ladder
    // now rather than waiting up to 5 min on the slow tier. (#1309)
    QObject::connect(&bleManager, &BLEManager::bleStackRecovered,
                     [&de1Device, &de1ReconnectTimer, &de1ReconnectAttempt]() {
        if (de1Device.isConnected() || de1Device.isConnecting()) return;
        de1ReconnectAttempt = 0;
        de1ReconnectTimer.start(500);
        DIAG_DEBUG(DE1, "main") << "DE1 reconnect: BLE stack recovered — restarting reconnect ladder";
    });

    // connectedChanged() can fire repeatedly while already disconnected
    // (DE1Device::disconnect() emits it unconditionally), so de1WasActive
    // edge-tracks it: spurious inactive→inactive emissions would otherwise reset
    // the attempt counter and scramble the backoff schedule.
    QObject::connect(&de1Device, &DE1Device::connectedChanged,
                     [&de1Device, &de1ReconnectTimer, &de1ReconnectAttempt, &settings, &de1WasActive, &bleManager,
                      de1RetryDelayMs
#ifndef Q_OS_IOS
                     , &usbManager
#endif
                     ]() {
        const bool isConnected = de1Device.isConnected();
        const bool isActive = isConnected || de1Device.isConnecting();
        // Feed the BLE-stack-wedge detector the DE1 link state (#1309).
        bleManager.noteDe1Connected(isConnected);
        if (!de1WasActive && !isActive) {
            return;
        }
        const bool wasActive = de1WasActive;
        de1WasActive = isActive;

        if (isConnected) {
            de1ReconnectTimer.stop();
            de1ReconnectAttempt = 0;
        } else if (wasActive) {
#ifndef Q_OS_IOS
            if (usbManager.isDe1Connected()) {
                return;
            }
#endif
            if (settings.machineAddress().isEmpty()) {
                DIAG_DEBUG(DE1, "main") << "DE1 reconnect: no saved address — skipping auto-reconnect";
            } else if (!de1ReconnectTimer.isActive()) {
                // Distinguish a fresh disconnect (counter 0) from a failed
                // mid-schedule retry, or the backoff never escalates (#1309).
                //
                // This branch schedules every retry after the first: the timer
                // callback's "already connected/connecting" early-return bails
                // without rescheduling, then the connecting→disconnected emission
                // lands here while the timer is idle.
                if (de1ReconnectAttempt == 0) {
                    de1ReconnectTimer.start(5000);
                    DIAG_DEBUG(DE1, "main") << "DE1 reconnect: scheduled first retry in 5000 ms";
                } else {
                    const int delay = de1RetryDelayMs(de1ReconnectAttempt);
                    de1ReconnectTimer.start(delay);
                    DIAG_DEBUG(DE1, "main") << "DE1 reconnect: attempt" << de1ReconnectAttempt
                             << "failed, next retry in" << delay << "ms";
                }
            }
        }
    });

    QObject::connect(&bleManager, &BLEManager::scaleDiscovered, handlerScope.get(),
                     [&physicalScale, &flowScale, &machineState, &mainController, &bleManager, &settings, &timingController, &de1Device, &weightProcessor, &scaleProxy, &scaleReconnectTimer, &scaleReconnectAttempt, &scaleAutoReconnectSuppressed, &scaleLcdRestorePending, &screensaverManager
                     // For the scale connection made below
                     , handlerScopePtr = handlerScope.get()
#ifndef Q_OS_IOS
                     , &usbScaleManager
#endif
                     ](const QBluetoothDeviceInfo& device, const QString& type) {
        // A fresh mDNS resolution (BLEManager::pendingWifiResolvedIp()) is dialed
        // first via connectToHost()'s preferredIp but never cached: the cache is
        // written only by verified connects (DecentScaleWifi::onRecognizedAsHds)
        // and eviction, so a stale scan-time IP cannot clobber a fresher one.
#ifndef Q_OS_IOS
        // Tear down an active USB scale FIRST: it lives in UsbScaleManager, outside
        // physicalScale, and would otherwise keep feeding weight too.
        // disconnectScale() keeps it AVAILABLE (still plugged in).
        if (usbScaleManager.scale()) {
            QObject::disconnect(usbScaleManager.scale(), &ScaleDevice::weightChanged,
                                &mainController, &MainController::onScaleWeightChanged);
            QObject::disconnect(usbScaleManager.scale(), &ScaleDevice::weightSampleReceived,
                                &weightProcessor, &WeightProcessor::processWeight);
        }
        // Unconditional: also cancels a USB connect waiting on the DE1 probe.
        usbScaleManager.disconnectScale();
#endif
        // Single-scale invariant: at most one physical scale is connected at a
        // time. This caps concurrent forced-HIGH BLE links at two — DE1 + scale —
        // the proven-good PR Kulitorum/Decenza#1097 baseline; a third reintroduces
        // the GATT-scheduler contention that tears the weakest link down. A
        // non-primary link must stay BALANCED / unmanaged like the refractometer's.
        if (physicalScale && physicalScale->isConnected()) {
            return;
        }

        if (de1Device.isConnected() || de1Device.isConnecting()) {
            bleManager.stopScan();
        }

        if (physicalScale) {
            // Compare via enum to handle format differences (e.g., "decent" vs "Decent Scale")
            if (ScaleFactory::resolveScaleType(physicalScale->type()) != ScaleFactory::resolveScaleType(type)) {
                DIAG_DEBUG(SCALE, "main") << "Scale type changed from" << physicalScale->type() << "to" << type << "- creating new scale";
                // IMPORTANT: Clear all references before deleting the scale to prevent dangling pointers
                machineState.setScale(&flowScale);
                timingController.setScale(&flowScale);
                QObject::connect(&flowScale, &ScaleDevice::weightSampleReceived,
                                 &weightProcessor, &WeightProcessor::processWeight);
                bleManager.setScaleDevice(nullptr);
                physicalScale.reset();
                if (scaleReconnectTimer.isActive()) {
                    bleManager.scaleInfo(QStringLiteral("Reconnect stopped (scale type changed)"),
                                         QStringLiteral("main"));
                }
                scaleReconnectTimer.stop();
                // NOTE: scaleReconnectAttempt is deliberately NOT cleared here.
                // This runs SYNCHRONOUSLY inside a reconnect tick
                // (tryDirectConnectToScale() emits scaleDiscovered({}, "decent-wifi")
                // directly), and with a wifi: primary and an unconnectable BLE
                // Decent scale the type alternates every cycle. User-driven cases
                // clear it in disconnectScaleRequested.
            } else {
                machineState.setScale(physicalScale.get());
                timingController.setScale(physicalScale.get());
                scaleProxy.setTarget(physicalScale.get());
                if (type == ScaleTypeIds::scaleTypeId(ScaleType::DecentScaleWifi)) {
                    if (auto* wifi = qobject_cast<DecentScaleWifi*>(physicalScale.get())) {
                        wireWifiScaleDriver(wifi, settings, bleManager);
                        // Use the endpoint the scale advertised over DNS-SD
                        // (:80/snapshot when discovery had no TXT data), and a
                        // just-resolved IP rather than re-resolving ".local".
                        wifi->setEndpoint(bleManager.pendingWifiPort(),
                                          bleManager.pendingWifiPath());
                        wifi->connectToHost(bleManager.pendingWifiHostname(),
                                            bleManager.pendingWifiResolvedIp());
                    }
                } else {
                    physicalScale->connectToDevice(device);
                }
                return;
            }
        }

        physicalScale = ScaleFactory::createScale(device, type);
        if (!physicalScale) {
            DIAG_WARN(SCALE, "main") << "Failed to create scale for type:" << type;
            return;
        }

        // A BLE identifier is the MAC/UUID.
        const bool isWifi = (type == ScaleTypeIds::scaleTypeId(ScaleType::DecentScaleWifi));
        const QString hostname = isWifi ? bleManager.pendingWifiHostname() : QString();
        const QString deviceId = isWifi ? (QStringLiteral("wifi:") + hostname)
                                         : getDeviceIdentifier(device);
        // Hostname-derived label, so two WiFi scales are distinguishable in
        // Known Devices (see pendingWifiDisplayName()).
        const QString displayName = isWifi ? bleManager.pendingWifiDisplayName()
                                            : device.name();
        // Manual "Add WiFi Scale" entries DEFER persistence until the endpoint
        // validates as an HDS scale (DecentScaleWifi::recognizedAsHds), so a typo
        // or random LAN host is never saved as the primary. If the connection
        // timer trips first, manualWifiValidationFailed reaches QML instead. (#1281)
        const bool deferPersistence = isWifi && bleManager.isManualWifiConnect();
        // A temporary WiFi→BLE fallback connect does NOT rewrite the saved WiFi
        // primary, so the next launch retries WiFi first.
        const bool isFallbackConnect = !isWifi && bleManager.isWifiFallbackToBleActive();
        if (deferPersistence) {
            bleManager.scaleInfo(
                QStringLiteral("Validating manual WiFi scale at %1 — deferring persistence "
                               "until it answers as an HDS (%2)").arg(hostname, deviceId),
                QStringLiteral("main"));
        } else {
            settings.addKnownScale(deviceId, type, displayName);
            if (!isFallbackConnect) {
                settings.setPrimaryScale(deviceId);
                bleManager.setSavedScaleAddress(deviceId, type, displayName);
            } else {
                bleManager.scaleInfo(
                    QStringLiteral("WiFi fallback connected to %1 — saved WiFi primary %2 preserved")
                        .arg(displayName, settings.scaleAddress()),
                    QStringLiteral("main"));
            }
        }

        machineState.setScale(physicalScale.get());
        timingController.setScale(physicalScale.get());

        // For auto-scan control
        bleManager.setScaleDevice(physicalScale.get());

        // Forward scale-level errors to the error dialog. Transient connect failures
        // are log-only inside the drivers (PR Kulitorum/Decenza#1285, PR Kulitorum/Decenza#1292,
        // PR Kulitorum/Decenza#1253); what reaches here is ACTIONABLE, e.g. a WiFi 503
        // the retry loop can't resolve.
        QObject::connect(physicalScale.get(), &ScaleDevice::errorOccurred,
                         &bleManager, &BLEManager::errorOccurred);

        QObject::disconnect(&flowScale, &ScaleDevice::weightChanged,
                            &mainController, &MainController::onScaleWeightChanged);
        QObject::disconnect(&flowScale, &ScaleDevice::weightSampleReceived,
                            &weightProcessor, &WeightProcessor::processWeight);

        // Permanent for the scale's lifetime. The WeightProcessor connection is
        // managed by the connectedChanged lambda below, to avoid double-connecting.
        QObject::connect(physicalScale.get(), &ScaleDevice::weightChanged,
                         &mainController, &MainController::onScaleWeightChanged);

        // Connection-priority backoff (#1093/#1176): feed the scale-agnostic
        // transport its detection inputs, with the transport as context so they
        // auto-disconnect on a scale-type change. No-op for transports keeping
        // the base virtual no-ops (e.g. CoreBluetooth / iOS-macOS).
        //
        // The WeightProcessor signals are cross-thread and pinned
        // Qt::QueuedConnection: the slots touch the QLowEnergyController on the
        // main thread. de1LinkFault (re-emitted by de1Device, stable across DE1
        // transport swaps) is same-thread and deliberately left AutoConnection,
        // which self-corrects if the DE1 layer ever moves to a worker thread.
        if (ScaleBleTransport* scaleTransport = physicalScale->bleTransport()) {
            QObject::connect(&de1Device, &DE1Device::de1LinkFault,
                             scaleTransport, &ScaleBleTransport::onDe1LinkFault);
            QObject::connect(&weightProcessor, &WeightProcessor::scaleFeedStalled,
                             scaleTransport, &ScaleBleTransport::onScaleFeedStalled,
                             Qt::QueuedConnection);
            // Recovery counterpart (observe-mode change).
            QObject::connect(&weightProcessor, &WeightProcessor::scaleFeedResumed,
                             scaleTransport, &ScaleBleTransport::onScaleFeedResumed,
                             Qt::QueuedConnection);
            // Confirmed-stall trigger (epoch-scope-and-stall-confirm): this, not
            // scaleFeedStalled, drives the enforce backoff.
            QObject::connect(&weightProcessor, &WeightProcessor::scaleFeedStallConfirmed,
                             scaleTransport, &ScaleBleTransport::onScaleFeedStallConfirmed,
                             Qt::QueuedConnection);
            // #1176: during an espresso cycle a triggered backoff DEFERS the
            // skip-HIGH teardown instead of bouncing the scale mid-shot; an idle
            // backoff still reconnects immediately. Both main-thread.
            QObject::connect(&machineState, &MachineState::espressoCycleStarted,
                             scaleTransport, [scaleTransport]() {
                                 scaleTransport->setShotActive(true);
                             });
            QObject::connect(&machineState, &MachineState::shotEnded,
                             scaleTransport, [scaleTransport]() {
                                 scaleTransport->setShotActive(false);
                             });
        }

        QObject::connect(physicalScale.get(), &ScaleDevice::connectedChanged, handlerScopePtr,
                         [&physicalScale, &flowScale, &machineState, &bleManager, &mainController, &timingController, &weightProcessor, &scaleProxy, &scaleReconnectTimer, &scaleReconnectAttempt, &settings, &scaleAutoReconnectSuppressed, &scaleLcdRestorePending, &screensaverManager]() {
            if (physicalScale && physicalScale->isConnected()) {
                scaleReconnectTimer.stop();
                scaleReconnectAttempt = 0;
                scaleAutoReconnectSuppressed = false;
                // A scale that connects while the screensaver is up keeps its
                // display off until screensaver exit or DE1 wake calls wake(). The
                // screensaver, not the DE1 phase, says nobody is looking.
                const bool holdDisplay = screensaverManager.screensaverActive();
                physicalScale->setDisplayHeldOff(holdDisplay);
                if (holdDisplay) {
                    DIAG_DEBUG(SCALE, "main") << "Scale connected under the screensaver - keeping its display off";
                    physicalScale->disableLcd();
                } else if (scaleLcdRestorePending) {
                    // BT keepScaleOn=true: the LCD was turned off at DE1 sleep and
                    // the link dropped before the wake handler could restore it.
                    DIAG_DEBUG(SCALE, "main") << "Scale reconnected with LCD-restore pending - waking";
                    physicalScale->wake();
                    scaleLcdRestorePending = false;
                }
                machineState.setScale(physicalScale.get());
                timingController.setScale(physicalScale.get());
                scaleProxy.setTarget(physicalScale.get());
                QObject::disconnect(&flowScale, &ScaleDevice::weightChanged,
                                    &mainController, &MainController::onScaleWeightChanged);
                QObject::disconnect(&flowScale, &ScaleDevice::weightSampleReceived,
                                    &weightProcessor, &WeightProcessor::processWeight);
                QObject::connect(physicalScale.get(), &ScaleDevice::weightSampleReceived,
                                 &weightProcessor, &WeightProcessor::processWeight);
                mainController.mqttClient()->onScaleConnectedChanged(true);
                settings.setUseFlowScale(false);
                DIAG_DEBUG(SCALE, "main") << "Scale connected - switched to physical scale, disabled FlowScale";
            } else if (physicalScale) {
                machineState.setScale(&flowScale);
                timingController.setScale(&flowScale);
                scaleProxy.setTarget(&flowScale);
                QObject::disconnect(physicalScale.get(), &ScaleDevice::weightSampleReceived,
                                    &weightProcessor, &WeightProcessor::processWeight);
                QObject::connect(&flowScale, &ScaleDevice::weightChanged,
                                 &mainController, &MainController::onScaleWeightChanged);
                QObject::connect(&flowScale, &ScaleDevice::weightSampleReceived,
                                 &weightProcessor, &WeightProcessor::processWeight);
                mainController.mqttClient()->onScaleConnectedChanged(false);
                emit bleManager.scaleDisconnected();
                DIAG_DEBUG(SCALE, "main") << "Scale disconnected - switched to FlowScale";
                // Not while the DE1-sleep handler holds the reconnect (see
                // scaleAutoReconnectSuppressed); its wake branch re-arms it.
                if (scaleAutoReconnectSuppressed) {
                    DIAG_DEBUG(SCALE, "main") << "Scale disconnect was deliberate (DE1-sleep) - auto-reconnect suppressed until DE1 wakes";
                } else {
                    bleManager.requestScaleReconnectRampRestart(
                        QStringLiteral("Scale disconnected, weight now estimated from flow"));
                }
            }
        });

        scaleProxy.setTarget(physicalScale.get());

        if (isWifi) {
            if (auto* wifi = qobject_cast<DecentScaleWifi*>(physicalScale.get())) {
                wireWifiScaleDriver(wifi, settings, bleManager);
                // For manual entries: commit the deferred persistence ONLY after
                // the endpoint validates as HDS, and surface a failure otherwise.
                // SingleShotConnection: the driver emits recognizedAsHds and
                // recognitionFailed mutually exclusively per attempt.
                //
                // BLEManager's 20 s connection timer stops at WS-connect time, so
                // a WS server that sends no HDS frame in 5 s never reaches
                // onScaleConnectionTimeout; recognitionFailed covers it. (#1281)
                if (deferPersistence) {
                    QObject::connect(wifi, &DecentScaleWifi::recognizedAsHds,
                                     &bleManager,
                                     [&settings, &bleManager, deviceId, type, displayName, hostname]() {
                        bleManager.scaleInfo(
                            QStringLiteral("Manual WiFi scale at %1 validated as HDS — "
                                           "committing persistence (%2)").arg(hostname, deviceId),
                            QStringLiteral("main"));
                        settings.addKnownScale(deviceId, type, displayName);
                        settings.setPrimaryScale(deviceId);
                        bleManager.setSavedScaleAddress(deviceId, type, displayName);
                        emit bleManager.manualWifiValidationSucceeded(hostname);
                    },
                    Qt::SingleShotConnection);
                    QObject::connect(wifi, &DecentScaleWifi::recognitionFailed,
                                     &bleManager,
                                     [&bleManager, hostname]() {
                        bleManager.scaleWarn(
                            QStringLiteral("Manual WiFi scale at %1 connected but did not "
                                           "respond as HDS").arg(hostname),
                            QStringLiteral("main"));
                        emit bleManager.manualWifiValidationFailed(hostname);
                        // onRecognitionTimeout aborts the socket but the driver
                        // stays alive as `physicalScale`, and the next tick would
                        // re-dial the unvalidated hostname on it. This resets it.
                        emit bleManager.disconnectScaleRequested();
                    },
                    Qt::SingleShotConnection);
                }
                // pendingWifiResolvedIp() is empty for manual-typed entries and
                // cache-driven reconnects, which fall through to the cached IP /
                // hostname-resolve path.
                wifi->setEndpoint(bleManager.pendingWifiPort(), bleManager.pendingWifiPath());
                wifi->connectToHost(hostname, bleManager.pendingWifiResolvedIp());
            }
        } else {
            physicalScale->connectToDevice(device);
        }
    });

    // Handle disconnect request when starting a new scan
    QObject::connect(&bleManager, &BLEManager::disconnectScaleRequested, handlerScope.get(),
                     [&physicalScale, &flowScale, &machineState, &scaleProxy, &mainController, &bleManager, &timingController, &weightProcessor, &scaleReconnectTimer, &scaleReconnectAttempt, &scaleAutoReconnectSuppressed, &wasInSleep, &scaleLcdRestorePending]() {
        scaleReconnectTimer.stop();
        // Clear the outgoing scale's sleep-related state, or the wake handler and
        // LCD-restore flag stay armed for a now-deleted scale.
        scaleAutoReconnectSuppressed = false;
        wasInSleep = false;
        scaleLcdRestorePending = false;
        scaleReconnectAttempt = 0;
        if (physicalScale) {
            DIAG_DEBUG(SCALE, "main") << "Disconnecting scale before scan";
            machineState.setScale(&flowScale);
            timingController.setScale(&flowScale);
            scaleProxy.setTarget(&flowScale);
            // Disconnect first to avoid duplicate connections if connectedChanged fires during reset().
            QObject::disconnect(&flowScale, &ScaleDevice::weightChanged,
                                &mainController, &MainController::onScaleWeightChanged);
            QObject::disconnect(&flowScale, &ScaleDevice::weightSampleReceived,
                                &weightProcessor, &WeightProcessor::processWeight);
            QObject::connect(&flowScale, &ScaleDevice::weightChanged,
                             &mainController, &MainController::onScaleWeightChanged);
            QObject::connect(&flowScale, &ScaleDevice::weightSampleReceived,
                             &weightProcessor, &WeightProcessor::processWeight);
            mainController.mqttClient()->onScaleConnectedChanged(false);
            bleManager.setScaleDevice(nullptr);
            physicalScale.reset();
        }
    });

    // === Refractometer (DiFluid R1 / R2 / RS) ===
    // The `refractometer` unique_ptr is declared up with the engine (see the note
    // there). The proxy normally has no target: a refractometer is only connected
    // while the post-shot review page has it open.
    RefractometerForeign::s_singletonInstance = &refractometerProxy;

    if (!settings.savedRefractometerAddress().isEmpty()) {
        bleManager.setSavedRefractometerAddress(settings.savedRefractometerAddress(),
                                                 settings.savedRefractometerName());
    }

    QObject::connect(&bleManager, &BLEManager::refractometerDiscovered, handlerScope.get(),
                     [&refractometer, &refractometerProxy, &bleManager, &settings](const QBluetoothDeviceInfo& device) {
        bleManager.refractometerDebug(
            QStringLiteral("Discovered %1 (existing instance=%2, connected=%3)")
                .arg(getDeviceIdentifier(device),
                     refractometer ? QString::number(reinterpret_cast<quintptr>(refractometer.get()), 16)
                                    : QStringLiteral("none"),
                     (refractometer && refractometer->isConnected()) ? QStringLiteral("true")
                                                                     : QStringLiteral("false")),
            QStringLiteral("main"));
        if (refractometer && refractometer->isConnected()) {
            if (getDeviceIdentifier(device) == settings.savedRefractometerAddress()) {
                bleManager.refractometerDebug(
                    QStringLiteral("Same device already connected — ignoring discovery (no churn)"),
                    QStringLiteral("main"));
                return;
            }
        }

        // Disconnect first (emits signals while pointers are still valid), then
        // clear raw pointer holders
        if (refractometer) {
            bleManager.refractometerDebug(
                QStringLiteral("Tearing down previous instance=%1 (connected=%2) to recreate")
                    .arg(QString::number(reinterpret_cast<quintptr>(refractometer.get()), 16),
                         refractometer->isConnected() ? QStringLiteral("true") : QStringLiteral("false")),
                QStringLiteral("main"));
            refractometer->disconnectFromDevice();
            bleManager.setRefractometerDevice(nullptr);
            refractometerProxy.setTarget(nullptr);
        }

#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
        auto* transport = new CoreBluetoothScaleBleTransport();
#else
        auto* transport = new QtScaleBleTransport();
#endif
        // Anything paired as a refractometer that is not an R1 or RS is driven as an R2.
        switch (refractometerModelForName(device.name())) {
        case RefractometerModel::R1:
            refractometer = std::make_unique<DiFluidR1>(transport);
            break;
        case RefractometerModel::RS:
            refractometer = std::make_unique<DiFluidRS>(transport);
            break;
        default:
            refractometer = std::make_unique<DiFluidR2>(transport);
        }
        // INFO: precedes either "Connected and ready for measurements" or silence.
        // The instance address pairs this line with a teardown above.
        bleManager.refractometerInfo(
            QStringLiteral("Connecting to %1 (instance=%2)")
                .arg(device.name(),
                     QString::number(reinterpret_cast<quintptr>(refractometer.get()), 16)),
            QStringLiteral("main"));
        transport->setLinkRole(ScaleBleTransport::LinkRole::Refractometer);
        refractometer->connectToDevice(device);

        bleManager.setRefractometerDevice(refractometer.get());
        refractometerProxy.setTarget(refractometer.get());

        settings.setSavedRefractometerAddress(getDeviceIdentifier(device));
        settings.setSavedRefractometerName(device.name());
        bleManager.setSavedRefractometerAddress(getDeviceIdentifier(device), device.name());

        // Measurement errors ("No liquid detected", …) answer a user tap, so they
        // go to the error dialog.
        QObject::connect(refractometer.get(), &RefractometerDevice::errorOccurred,
                         &bleManager, &BLEManager::refractometerErrorOccurred);
        QObject::connect(refractometer.get(), &RefractometerDevice::connectFailed,
                         &bleManager, &BLEManager::reportRefractometerConnectFailure);

        // Auto Test lives in Settings, since the R2 is only connected on the post-shot
        // review page; the driver applies it on every connect, writing only on a change.
        if (refractometer->supportsAutoTest()) {
            RefractometerDevice* refPtr = refractometer.get();
            // Test count stays at the device default of 1: hardware runs put the
            // single-reading scatter at about 0.011% TDS, so averaging three buys
            // roughly 0.005%, below the device's 0.01% reporting step.
            const auto applyAutoTest = [refPtr, &settings]() {
                if (!refPtr->isConnected()) return;
                refPtr->setAutoTest(settings.app()->refractometerAutoTest());
            };
            QObject::connect(refPtr, &RefractometerDevice::connectedChanged, refPtr, applyAutoTest);
            QObject::connect(settings.app(), &SettingsApp::refractometerAutoTestChanged,
                             refPtr, applyAutoTest);
        }

        bleManager.refractometerDebug(QStringLiteral("Created and connecting to %1").arg(device.name()),
                                      QStringLiteral("main"));
    });

    QObject::connect(&bleManager, &BLEManager::disconnectRefractometerRequested, handlerScope.get(),
                     [&refractometer, &refractometerProxy, &bleManager,
                      &refractometerReconnectTimer, &refractometerReconnectAttempt]() {
        if (refractometer) {
            bleManager.refractometerDebug(QStringLiteral("Forget requested, disconnecting"),
                                          QStringLiteral("main"));
            refractometer->disconnectFromDevice();
            bleManager.setRefractometerDevice(nullptr);
            refractometerProxy.setTarget(nullptr);
            refractometer.reset();
        }
        // LAST: disconnectFromDevice() and setRefractometerDevice(nullptr) both
        // emit refractometerConnectedChanged, which re-arms this tick if the hunt
        // is on. clearSavedRefractometer() emits this request last.
        refractometerReconnectTimer.stop();
        refractometerReconnectAttempt = 0;
    });

    QObject::connect(&refractometerReconnectTimer, &QTimer::timeout,
                     [&bleManager, &settings, &refractometerReconnectAttempt,
                      &refractometerReconnectTimer, &reconnectDelays, reconnectDelayMs]() {
        // Every reason this tick stops, decided in one place, reported in one line.
        // Each stops rather than reschedules: the corresponding change (hunt
        // reopened, BLE re-enabled, a new address saved) re-arms the timer.
        QString stopReason;
        if (settings.savedRefractometerAddress().isEmpty()) {
            stopReason = QStringLiteral("no refractometer is paired");
        } else if (!bleManager.isRefractometerHunt()) {
            // setRefractometerHunt(true) resumes directly (an immediate scan plus
            // onScanFinished chaining).
            stopReason = QStringLiteral("the review page is closed — will resume when it reopens");
        } else if (bleManager.isRefractometerConnected()) {
            stopReason = QStringLiteral("already connected");
        } else if (bleManager.isDisabled()) {
            stopReason = QStringLiteral("BLE is off (simulator mode) — will resume when it is re-enabled");
        } else if (bleManager.firmwareUpdateActive()) {
            stopReason = QStringLiteral("DE1 firmware update is active — will resume when it ends");
        }
        if (!stopReason.isEmpty()) {
            bleManager.refractometerDebug(
                QStringLiteral("Auto-reconnect tick stopping: %1").arg(stopReason),
                QStringLiteral("main"));
            return;
        }

        // The chain is alive — reschedule without spending a rung of the ramp.
        // This tick is a RECOVERY path: with a scan in flight,
        // tryDirectConnectToRefractometer() would decline anyway.
        //
        // isScanningForScales() is NOT hunt-scoped (blemanager.cpp warns about
        // this flag): a user scan or the scale ladder sets it too. Still correct,
        // because every scan finishes through the shared onScanFinished(), whose
        // hunt re-chain fires regardless of who started it.
        //
        // Not incrementing matters: a chain that died later (BLEManager::onScanError
        // deliberately does not re-chain) would otherwise wait 60 s instead of 5 s.
        // Re-arms at the FIRST rung, since hunt windows are short (four in one
        // device session, the longest 120 s).
        //
        // Silent on purpose: at a 5 s cadence a line here would dominate every
        // hunt window.
        if (bleManager.isScanningForScales()) {
            refractometerReconnectTimer.start(reconnectDelays[0]);
            return;
        }

        // Past every guard, so this really does scan. Only the bounded retry ramp
        // needs an attempt receipt.
        const int attempt = refractometerReconnectAttempt + 1;
        const QString attemptMsg = QStringLiteral("Auto-reconnect attempt %1").arg(attempt);
        if (refractometerReconnectAttempt < static_cast<int>(reconnectDelays.size())) {
            bleManager.refractometerInfo(attemptMsg, QStringLiteral("main"));
        }
        bleManager.tryDirectConnectToRefractometer();
        refractometerReconnectAttempt++;
        refractometerReconnectTimer.start(reconnectDelayMs(refractometerReconnectAttempt));
    });

    // Reconcile the same retry ladder on connection, hunt, BLE availability
    // and firmware-suspension edges. In particular, firmware teardown stops
    // the timer even when a browser keeps its review-page hunt open; resuming
    // must re-arm it so a later scan error can recover without reopening it.
    connectRefractometerRecovery(&bleManager, handlerScope.get(),
        &refractometerReconnectTimer, refractometerReconnectAttempt, reconnectDelays[0],
        [&settings] { return !settings.savedRefractometerAddress().isEmpty(); },
        [&bleManager, &reconnectDelays] {
            bleManager.refractometerDebug(
                QStringLiteral("Reconnect: arming recovery tick in %1 ms").arg(reconnectDelays[0]),
                QStringLiteral("main"));
        });

    // No refractometer auto-connect at startup: it is pursued when the post-shot
    // review page opens (refractometerHuntChanged arms the tick above).

#ifndef Q_OS_IOS
    QObject::connect(&usbScaleManager, &UsbScaleManager::scaleDiscovered,
                     [&physicalScale, &flowScale, &machineState, &mainController, &scaleProxy,
                      &bleManager, &timingController, &weightProcessor, &settings](UsbDecentScale* usbScale) {
        if (physicalScale && physicalScale->isConnected()) {
            bleManager.scaleDebug(QStringLiteral("USB scale available but a BLE scale is already "
                                                 "connected — ignoring"), QStringLiteral("main"));
            return;
        }

        // A disconnected BLE scale
        if (physicalScale) {
            machineState.setScale(&flowScale);
            timingController.setScale(&flowScale);
            bleManager.setScaleDevice(nullptr);
            physicalScale.reset();
        }

        machineState.setScale(usbScale);
        timingController.setScale(usbScale);
        scaleProxy.setTarget(usbScale);

        QObject::disconnect(&flowScale, &ScaleDevice::weightChanged,
                            &mainController, &MainController::onScaleWeightChanged);
        QObject::disconnect(&flowScale, &ScaleDevice::weightSampleReceived,
                            &weightProcessor, &WeightProcessor::processWeight);

        QObject::connect(usbScale, &ScaleDevice::weightChanged,
                         &mainController, &MainController::onScaleWeightChanged);
        QObject::connect(usbScale, &ScaleDevice::weightSampleReceived,
                         &weightProcessor, &WeightProcessor::processWeight);

        // NOTE: deliberately NOT wiring usbScale's errorOccurred to the error
        // dialog: UsbDecentScale emits nothing there (#1658), and
        // UsbScaleManager::connectToScale() recovers from each of its failures.
        // A future user-actionable USB error should re-add it deliberately, with
        // a translated message.

        // Always set as primary: unlike BLE/WiFi there is no fallback path, so
        // selecting USB is always an explicit primary choice.
        const QString kUsbScaleAddress = QStringLiteral("usb:decent");
        const QString kUsbScaleType = QStringLiteral("decent-usb");
        const QString kUsbScaleName = QStringLiteral("Half Decent Scale (USB)");
        settings.addKnownScale(kUsbScaleAddress, kUsbScaleType, kUsbScaleName);
        settings.setPrimaryScale(kUsbScaleAddress);
        bleManager.setSavedScaleAddress(kUsbScaleAddress, kUsbScaleType, kUsbScaleName);

        mainController.mqttClient()->onScaleConnectedChanged(true);

        bleManager.scaleInfo(QStringLiteral("Switched to USB scale: %1").arg(usbScale->name()),
                             QStringLiteral("main"));
    });

    QObject::connect(&usbScaleManager, &UsbScaleManager::scaleLost,
                     [&physicalScale, &flowScale, &machineState, &mainController, &scaleProxy,
                      &timingController, &weightProcessor, &usbScaleManager, &bleManager]() {
        if (usbScaleManager.scale()) {
            QObject::disconnect(usbScaleManager.scale(), &ScaleDevice::weightChanged,
                                &mainController, &MainController::onScaleWeightChanged);
            QObject::disconnect(usbScaleManager.scale(), &ScaleDevice::weightSampleReceived,
                                &weightProcessor, &WeightProcessor::processWeight);
        }

        if (physicalScale && physicalScale->isConnected()) {
            machineState.setScale(physicalScale.get());
            timingController.setScale(physicalScale.get());
            scaleProxy.setTarget(physicalScale.get());
            bleManager.scaleInfo(QStringLiteral("USB scale lost — falling back to BLE scale"),
                                 QStringLiteral("main"));
        } else {
            machineState.setScale(&flowScale);
            timingController.setScale(&flowScale);
            scaleProxy.setTarget(&flowScale);
            QObject::connect(&flowScale, &ScaleDevice::weightChanged,
                             &mainController, &MainController::onScaleWeightChanged);
            QObject::connect(&flowScale, &ScaleDevice::weightSampleReceived,
                             &weightProcessor, &WeightProcessor::processWeight);
            bleManager.scaleInfo(QStringLiteral("USB scale lost — falling back to FlowScale"),
                                 QStringLiteral("main"));
            // Only on the FlowScale fallback: falling back to a connected BLE
            // scale is a switch, not a disconnect.
            emit bleManager.scaleDisconnected();
        }

        mainController.mqttClient()->onScaleConnectedChanged(false);
    });

    // USB scale presence (probe-confirmed, NOT connected): list it as selectable.
    // Auto-connect ONLY when it is the saved primary, so the same scale can be
    // tested over Bluetooth/WiFi.
    QObject::connect(&usbScaleManager, &UsbScaleManager::usbScaleAvailable,
                     [&bleManager, &usbScaleManager, &settings]() {
        bleManager.setUsbScaleAvailable(true, QStringLiteral("Half Decent Scale (USB)"));
        if (settings.scaleAddress() == QStringLiteral("usb:decent")) {
            bleManager.scaleInfo(QStringLiteral("USB scale available and is saved primary — "
                                                "auto-connecting"), QStringLiteral("main"));
            usbScaleManager.connectToScale();
        } else {
            bleManager.scaleDebug(QStringLiteral("USB scale available — listed as selectable "
                                                 "(not auto-connecting)"), QStringLiteral("main"));
        }
    });
    QObject::connect(&usbScaleManager, &UsbScaleManager::usbScaleUnavailable,
                     [&bleManager]() {
        bleManager.setUsbScaleAvailable(false, QStringLiteral("Half Decent Scale (USB)"));
    });

    QObject::connect(&bleManager, &BLEManager::usbConnectRequested,
                     [&usbScaleManager]() {
        usbScaleManager.connectToScale();
    });

    // "Scan for Devices" covers USB too; the completion feeds back so the
    // composite "Scanning..." indicator waits for all three transports.
    QObject::connect(&bleManager, &BLEManager::usbProbeRequested,
                     [&usbScaleManager]() {
        usbScaleManager.probeNow();
    });
    QObject::connect(&usbScaleManager, &UsbScaleManager::probeFinished,
                     [&bleManager]() {
        bleManager.onUsbProbeFinished();
    });
#endif // !Q_OS_IOS

    // Read the canonical primaryScaleAddress (and its knownScales entry) rather than depending on
    // the orphan-heal keeping the legacy scale/* keys in sync: a drift between
    // them once stranded users with no auto-connect.
    QString savedScaleAddr = settings.primaryScaleAddress();
    QString savedScaleType;
    QString savedScaleName;
    if (!savedScaleAddr.isEmpty()) {
        for (const QVariant& v : settings.knownScales()) {
            const QVariantMap s = v.toMap();
            if (s.value("address").toString().compare(savedScaleAddr, Qt::CaseInsensitive) == 0) {
                savedScaleType = s.value("type").toString();
                savedScaleName = s.value("name").toString();
                break;
            }
        }
    }
    // Legacy keys if primary wasn't set (older builds, or before any scale connect).
    if (savedScaleAddr.isEmpty()) {
        savedScaleAddr = settings.scaleAddress();
        savedScaleType = settings.scaleType();
        savedScaleName = settings.scaleName();
    }
    if (!savedScaleAddr.isEmpty() && !savedScaleType.isEmpty()) {
        bleManager.setSavedScaleAddress(savedScaleAddr, savedScaleType, savedScaleName);
    }

    // Load saved DE1 address for direct wake connection
    QString savedDE1Addr = settings.machineAddress();
    if (!savedDE1Addr.isEmpty()) {
        bleManager.setSavedDE1Address(savedDE1Addr, QString());
    }

    // BLE scanning is started from QML after the first-run dialog is dismissed,
    // so the user can turn on their scale first.

    // Publish main()-owned instances to their compile-time QML singletons
    // (QML_FOREIGN wrappers in contextsingletons_qml.h / settings_qml.h), before
    // engine.load(). settings.h stays free of QtQml: CLI tools that do not link
    // Qt::Qml include it.
    SettingsForeign::s_singletonInstance = &settings;
    // Compile-time registration is what lets qmllint resolve the 3,668 QML references to this name.
    TranslationManagerForeign::s_singletonInstance = &translationManager;
    // Required before QML loads: TranslationManager.translate is a QJSValue property holding a
    // callable built from an engine, and qmlEngine(this) is null for an object the engine did
    // not create. Without this every translated string evaluates to undefined. See
    // translationmanager.h.
    translationManager.setJsEngine(&engine);
    BLEManagerForeign::s_singletonInstance = &bleManager;
    DE1DeviceForeign::s_singletonInstance = &de1Device;
    ScaleDeviceForeign::s_singletonInstance = &scaleProxy;
    scaleProxy.setTarget(&flowScale);  // FlowScale initially, re-pointed as hardware comes and goes
    MachineStateForeign::s_singletonInstance = &machineState;
    ShotDataModelForeign::s_singletonInstance = &shotDataModel;
    SteamDataModelForeign::s_singletonInstance = &steamDataModel;
    SteamHealthTrackerForeign::s_singletonInstance = &steamHealthTracker;
    // The macros put the TYPE in the registry; this call publishes the INSTANCE. Delete it and
    // build, qmllint and the suite stay green while every MainController.* binding resolves to
    // null. tst_qmlregistration asserts this call exists.
    MainControllerForeign::s_singletonInstance = &mainController;
    ProfileManagerForeign::s_singletonInstance = mainController.profileManager();
    // ScreensaverManager: QML's name for ScreensaverVideoManager. See contextsingletons_qml.h.
    ScreensaverManagerForeign::s_singletonInstance = &screensaverManager;
    AutoWakeManagerForeign::s_singletonInstance = &autoWakeManager;
    SensorCalibrationControllerForeign::s_singletonInstance = &sensorCalibration;
    BatteryManagerForeign::s_singletonInstance = &batteryManager;
    MemoryMonitorForeign::s_singletonInstance = &memoryMonitor;
    LocalNetworkAccessForeign::s_singletonInstance = &localNetworkAccess;
    memoryMonitor.setEngine(&engine);
    AccessibilityManagerForeign::s_singletonInstance = &accessibilityManager;
    ProfileStorageForeign::s_singletonInstance = &profileStorage;
    WeatherManagerForeign::s_singletonInstance = &weatherManager;
    CrashReporterForeign::s_singletonInstance = &crashReporter;
    WidgetLibraryForeign::s_singletonInstance = &widgetLibrary;
    McpServerForeign::s_singletonInstance = &mcpServer;
    ShotHistoryExporterForeign::s_singletonInstance = &shotHistoryExporter;
#ifndef Q_OS_IOS
    // Absent on iOS (no src/usb/, no SerialPort), where evaluating the names is a ReferenceError;
    // every QML call site is guarded on Qt.platform.os. See USBManagerForeign in
    // contextsingletons_qml.h.
    USBManagerForeign::s_singletonInstance = &usbManager;
    UsbScaleManagerForeign::s_singletonInstance = &usbScaleManager;
#endif

    // Declared above `engine` (see there); only the wiring is here, where its dependencies exist.
    flowCalibrationModel.setStorage(mainController.shotHistory());
    flowCalibrationModel.setSettings(settings.calibration());
    flowCalibrationModel.setDevice(&de1Device);
    FlowCalibrationModelForeign::s_singletonInstance = &flowCalibrationModel;

#if (defined(Q_OS_WIN) || defined(Q_OS_MACOS)) && defined(QT_DEBUG) && defined(DECENZA_SIMULATOR)
    // Declared above `engine` (see there). On every other build there is no instance and QML
    // reads the name as undefined, which main.qml's truthy guard expects.
    GHCSimulatorForeign::s_singletonInstance = &ghcSimulator;
#endif

    // QML_ELEMENT in a header is safe per-TARGET, not per-base-class (DocumentFormatter derives
    // from plain QObject): documentformatter.cpp is compiled ONLY by the Decenza target, and
    // fastlinerenderer.cpp goes into decenza_shotlib, which links Qt6::Quick. Apply that test to
    // the next header.

    // ShotProjection is a compile-time QML value type (QML_VALUE_TYPE in shotprojection.h).
    // qRegisterMetaType makes it usable on queued cross-thread connections.
    qRegisterMetaType<ShotProjection>("ShotProjection");
    ShotProjection::registerMetaTypeConverters();

    checkpoint("Context properties & type registration");

    // QTP0001 NEW policy uses the /qt/qml/ prefix.
    const QUrl url(u"qrc:/qt/qml/Decenza/qml/main.qml"_s);

    QObject::connect(&engine, &QQmlApplicationEngine::objectCreated,
        &app, [url, &checkpoint](QObject *obj, const QUrl &objUrl) {
            if (!obj && url == objUrl)
                QCoreApplication::exit(-1);
            else if (obj)
                checkpoint("QML objectCreated");
        }, Qt::QueuedConnection);

    engine.load(url);
    checkpoint("engine.load(main.qml) returned");
    weatherManager.setQmlReady();  // Unblock weather fetch; guards against #718 (crash during QML incubation)

    if (!engine.rootObjects().isEmpty()) {
        QQuickWindow* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        if (window) {
            relayClient.setWindow(window);
            // Which backend the device picked (Vulkan/GL/Metal/D3D) — for field reports of
            // rendering faults. Queued: the signal comes from the render thread. Logged now if
            // the first expose already initialised it.
            const auto logRhi = [window]() {
                const QSGRendererInterface* rif = window->rendererInterface();
                DIAG_INFO(APP, "main") << "Scene graph ready, RHI ="
                    << (rif ? graphicsApiName(rif->graphicsApi()) : "unknown");
            };
            QObject::connect(window, &QQuickWindow::sceneGraphInitialized, window, logRhi,
                             Qt::QueuedConnection);
            if (window->isSceneGraphInitialized())
                logRhi();
        }
    }

#ifdef DECENZA_SIMULATOR
    // NOTE: Declared outside the if-block so they survive through app.exec();
    // otherwise their signal connections dangle (use-after-free).
    std::unique_ptr<DE1Simulator> de1SimulatorPtr;
    std::unique_ptr<SimulatedScale> simulatedScalePtr;
#if (defined(Q_OS_WIN) || defined(Q_OS_MACOS)) && defined(QT_DEBUG) && defined(DECENZA_SIMULATOR)
    std::unique_ptr<QQmlApplicationEngine> ghcEnginePtr;
#endif

    if (settings.app()->simulationMode()) {
        de1SimulatorPtr = std::make_unique<DE1Simulator>();
        auto& de1Simulator = *de1SimulatorPtr;

        de1Device.setSimulator(&de1Simulator);
        ghcServiceSource.setSimulator(&de1Simulator);

        // INFO: the counterpart to "DE1 CONNECTED (BLE)", saying WHICH machine the
        // app is talking to, and why no real DE1 will ever appear.
        DE1_INFO_TAGGED("Simulator",
            QStringLiteral("Simulated DE1 attached — no real machine will be "
                           "scanned for or connected this session"));

        auto* pm = mainController.profileManager();
        // Guarded: `de1Simulator` lives in a unique_ptr declared AFTER `engine`,
        // while `pm`/`settings` are declared before it, so without a context
        // object these fire into freed stack during QML teardown.
        QObject::connect(pm, &ProfileManager::currentProfileChanged, handlerScope.get(),
                         [&de1Simulator, pm]() {
            de1Simulator.setProfile(pm->currentProfileObject());
        });
        de1Simulator.setProfile(pm->currentProfileObject());

        // Dose affects puck resistance simulation
        QObject::connect(settings.dye(), &SettingsDye::dyeBeanWeightChanged, handlerScope.get(),
                         [&de1Simulator, &settings]() {
            de1Simulator.setDose(settings.dye()->dyeBeanWeight());
        });
        de1Simulator.setDose(settings.dye()->dyeBeanWeight());

        // Finer grind = more resistance, can choke machine
        QObject::connect(settings.dye(), &SettingsDye::dyeGrinderSettingChanged, handlerScope.get(),
                         [&de1Simulator, &settings]() {
            de1Simulator.setGrindSetting(settings.dye()->dyeGrinderSetting());
        });
        de1Simulator.setGrindSetting(settings.dye()->dyeGrinderSetting());

        // DE1Device emits these on to MachineState
        QObject::connect(&de1Simulator, &DE1Simulator::stateChanged, [&de1Simulator, &de1Device]() {
            de1Device.setSimulatedState(de1Simulator.state(), de1Simulator.subState());
        });
        QObject::connect(&de1Simulator, &DE1Simulator::subStateChanged, [&de1Simulator, &de1Device]() {
            de1Device.setSimulatedState(de1Simulator.state(), de1Simulator.subState());
        });

        QObject::connect(&de1Simulator, &DE1Simulator::shotSampleReceived,
                         &de1Device, &DE1Device::emitSimulatedShotSample);

        // Idle-state steam temperature updates (fired when the app commands a
        // new steam target via setShotSettings — including Off presets).
        QObject::connect(&de1Simulator, &DE1Simulator::idleSteamTempChanged,
                         &de1Device, &DE1Device::setSimulatedIdleSteamTemp);

        simulatedScalePtr = std::make_unique<SimulatedScale>();
        auto& simulatedScale = *simulatedScalePtr;

        QObject::disconnect(&flowScale, &ScaleDevice::weightChanged,
                            &mainController, &MainController::onScaleWeightChanged);
        QObject::connect(&simulatedScale, &ScaleDevice::weightChanged,
                         &mainController, &MainController::onScaleWeightChanged);

        machineState.setScale(&simulatedScale);
        timingController.setScale(&simulatedScale);
        scaleProxy.setTarget(&simulatedScale);

        // Register as a known scale so UI gated on Settings.knownScales (keepScaleOn
        // toggle, alerts toggle, known-devices picker) is reachable in simulation.
        // Idempotent: addKnownScale dedupes by address. Removed on non-sim startup below.
        const QString kSimulatedScaleAddress = QStringLiteral("sim:00:00:00:00:00:00");
        settings.addKnownScale(kSimulatedScaleAddress,
                               QStringLiteral("simulated"),
                               QStringLiteral("Simulated Scale"));
        if (settings.primaryScaleAddress().isEmpty()) {
            settings.setPrimaryScale(kSimulatedScaleAddress);
        }

        QObject::disconnect(&flowScale, &ScaleDevice::weightSampleReceived,
                            &weightProcessor, &WeightProcessor::processWeight);

        // Disabled → isConnected()=false suppresses SAV skip, and weight signals
        // are cut so SAW doesn't fire either.
        auto applySimulatedScaleEnabled = [&de1Simulator, &simulatedScale, &weightProcessor, &settings]() {
            if (settings.app()->simulatedScaleEnabled()) {
                simulatedScale.simulateConnection();
                QObject::connect(&de1Simulator, &DE1Simulator::scaleWeightChanged,
                                 &simulatedScale, &SimulatedScale::setSimulatedWeight,
                                 Qt::UniqueConnection);
                QObject::connect(&simulatedScale, &ScaleDevice::weightSampleReceived,
                                 &weightProcessor, &WeightProcessor::processWeight,
                                 Qt::UniqueConnection);
            } else {
                simulatedScale.simulateDisconnection();
                QObject::disconnect(&de1Simulator, &DE1Simulator::scaleWeightChanged,
                                    &simulatedScale, &SimulatedScale::setSimulatedWeight);
                QObject::disconnect(&simulatedScale, &ScaleDevice::weightSampleReceived,
                                    &weightProcessor, &WeightProcessor::processWeight);
            }
        };
        QObject::connect(settings.app(), &SettingsApp::simulatedScaleEnabledChanged,
                         &simulatedScale, [applySimulatedScaleEnabled]() {
            applySimulatedScaleEnabled();
        });
        applySimulatedScaleEnabled();

        // Other platforms use the GHC layout widget instead of this window.
#if (defined(Q_OS_WIN) || defined(Q_OS_MACOS)) && defined(QT_DEBUG) && defined(DECENZA_SIMULATOR)
        ghcSimulator.setDE1Device(&de1Device);
        ghcSimulator.setDE1Simulator(&de1Simulator);

        ghcEnginePtr = std::make_unique<QQmlApplicationEngine>();
        auto& ghcEngine = *ghcEnginePtr;
        const QUrl ghcUrl(u"qrc:/qt/qml/Decenza/qml/simulator/GHCSimulatorWindow.qml"_s);
        QQmlComponent ghcComponent(&ghcEngine, ghcUrl);
        const QVariantMap ghcProperties{
            {QStringLiteral("controller"), QVariant::fromValue(static_cast<QObject*>(&ghcSimulator))},
            {QStringLiteral("translator"), QVariant::fromValue(static_cast<QObject*>(&translationManager))},
            {QStringLiteral("controllerAvailable"), true},
            {QStringLiteral("useSharedHidePreference"), true},
            {QStringLiteral("settingsApp"), QVariant::fromValue(static_cast<QObject*>(settings.app()))},
            {QStringLiteral("positionStore"), QVariant::fromValue(static_cast<QObject*>(&settings))},
            {QStringLiteral("initialX"), settings.value(QStringLiteral("ghcWindow/x"), -1).toReal()},
            {QStringLiteral("initialY"), settings.value(QStringLiteral("ghcWindow/y"), -1).toReal()}
        };
        if (QObject* ghcWindow = ghcComponent.createWithInitialProperties(ghcProperties,
                                                                          ghcEngine.rootContext())) {
            ghcWindow->setParent(&ghcEngine);
            DIAG_DEBUG(APP, "main") << "GHC Simulator: Window created successfully";
        } else {
            DIAG_WARN(APP, "main") << "GHC Simulator: Failed to create window"
                                    << ghcComponent.errors();
        }
#endif // desktop GHC window
    }
#endif // DECENZA_SIMULATOR

    // Purge the simulated-scale entry when not running in simulation mode, so a
    // prior simulation session's placeholder doesn't leak into the real connection UI.
    if (!settings.app()->simulationMode()) {
        settings.removeKnownScale(QStringLiteral("sim:00:00:00:00:00:00"));
    }

#ifdef Q_OS_ANDROID
    // After QML is loaded. SCREEN_ORIENTATION_SENSOR_LANDSCAPE = 6; 0 (SCREEN_ORIENTATION_LANDSCAPE)
    // shows upside down on some tablets, because "natural landscape" varies by manufacturer.
    QJniObject activity = QNativeInterface::QAndroidApplication::context();
    if (activity.isValid()) {
        activity.callMethod<void>("setRequestedOrientation", "(I)V", 6);

        // Read on the Qt main thread, before the Android UI-thread lambda
        const jint sdkVersion = QNativeInterface::QAndroidApplication::sdkVersion();

        // Immersive mode - must run on UI thread
        QNativeInterface::QAndroidApplication::runOnAndroidMainThread([activity, sdkVersion]() {
            QJniObject window = activity.callObjectMethod("getWindow", "()Landroid/view/Window;");
            if (window.isValid()) {
                // FLAG_LAYOUT_NO_LIMITS = 0x200 - extend window into navigation bar area
                window.callMethod<void>("addFlags", "(I)V", 0x200);

                QJniObject decorView = window.callObjectMethod("getDecorView", "()Landroid/view/View;");

                if (sdkVersion >= 30) {
                    // API 30+ (Android 11): WindowInsetsController, and no content offset
                    // for system bars. The deprecated API left a gap at the top on some
                    // tablets (e.g. Lenovo Tab One #582).
                    window.callMethod<void>("setDecorFitsSystemWindows", "(Z)V", false);

                    QJniObject insetsController = window.callObjectMethod(
                        "getInsetsController",
                        "()Landroid/view/WindowInsetsController;");
                    if (insetsController.isValid()) {
                        jint statusBars = QJniObject::callStaticMethod<jint>(
                            "android/view/WindowInsets$Type", "statusBars", "()I");
                        jint navBars = QJniObject::callStaticMethod<jint>(
                            "android/view/WindowInsets$Type", "navigationBars", "()I");
                        insetsController.callMethod<void>("hide", "(I)V",
                            statusBars | navBars);

                        // BEHAVIOR_SHOW_TRANSIENT_BARS_BY_GESTURE = 2
                        insetsController.callMethod<void>(
                            "setSystemBarsBehavior", "(I)V", 2);
                    }
                } else {
                    // API 28-29 only: mixing it with WindowInsetsController is
                    // unpredictable (one can override the other).
                    // IMMERSIVE_STICKY | FULLSCREEN | HIDE_NAVIGATION | LAYOUT_STABLE | LAYOUT_HIDE_NAVIGATION | LAYOUT_FULLSCREEN
                    // 0x1000 | 0x4 | 0x2 | 0x100 | 0x200 | 0x400 = 0x1706
                    if (decorView.isValid()) {
                        decorView.callMethod<void>("setSystemUiVisibility", "(I)V", 0x1706);
                    }
                }
            }
        });
    }

    // Sync launcher alias with persisted setting (APK updates reset component states)
    settings.app()->setLauncherMode(settings.app()->launcherMode());
#endif

    Keyboard::installDiagnostics();

    QObject::connect(&app, &QGuiApplication::applicationStateChanged, handlerScope.get(),
                     [&physicalScale, &bleManager, &settings, &batteryManager, &de1Device, &reconnectDelays, &de1ReconnectTimer, &de1ReconnectAttempt, &scaleAutoReconnectSuppressed, &refractometerReconnectTimer, &refractometerReconnectAttempt, &mainController](Qt::ApplicationState state) {
        static bool wasSuspended = false;

        // Every transition, so the log captures pre-suspend flickers (Inactive,
        // Hidden) that precede an activity destroy.
        const char* name = "Unknown";
        switch (state) {
            case Qt::ApplicationSuspended: name = "Suspended"; break;
            case Qt::ApplicationHidden:    name = "Hidden";    break;
            case Qt::ApplicationInactive:  name = "Inactive";  break;
            case Qt::ApplicationActive:    name = "Active";    break;
        }
        // Not bracketed, for the same reason as the startup timing line above.
            DIAG_DEBUG(APP, "main").noquote() << QStringLiteral("App state changed -> %1").arg(name);

        // Re-arm on any non-suspended state so a missed Active transition can't
        // strand the poll (see m_appActive in batterymanager.h).
        batteryManager.setAppActive(state != Qt::ApplicationSuspended);

        if (state == Qt::ApplicationSuspended) {
            wasSuspended = true;

            // Scale sleep is tied to the machine sleeping, not the app lifecycle.
            // On Android the scale link stays alive only while the DE1 foreground
            // service holds the wake lock; the reconnect-on-resume path below
            // handles a drop. DE1 is not slept either: it may be heating up.

            // IMPORTANT: Ensure charger is ON when backgrounded (unless the user
            // switched USB Charger off) so the tablet doesn't die.
            // setUsbChargerOnUrgent() puts the write at the FRONT of the shared GATT
            // queue — a position, not a bypass: it leaves one event-loop turn after
            // this call. That turn is available because this slot runs FROM the
            // event loop, and iOS does not suspend us inside our own slot. The
            // bluetooth-central background mode keeps CoreBluetooth alive longer.
            batteryManager.ensureChargerOn();

            // Flush queued database writes LAST: it pumps events, so it must not be
            // queued in front of ensureChargerOn(). aboutToQuit is not emitted when
            // the OS kills a backgrounded process (the common end on Android), so
            // this is the last hook a queued dose/note/rating gets. Usually a no-op
            // via drainDbWork()'s early-out; it defends against a freeze (cached-
            // process freezer, Doze) or kill before the worker reaches a task.
            //
            // It cannot hang the UI thread here, and that safety is NOT obvious:
            // drainDbWork relies on timers, and Android's dispatcher suppresses
            // timer activation while suspended (QEventLoop::X11ExcludeTimers,
            // qandroideventdispatcher.cpp:54-56) — which would block until resume.
            // It does not apply to us because that stopper is only registered when
            // blockEventLoopsWhenSuspended() is true (qandroideventdispatcher.cpp:12-14),
            // and android/AndroidManifest.xml.in declares
            // android.app.background_running="true", which sets
            // QT_BLOCK_EVENT_LOOPS_WHEN_SUSPENDED=0 (QtLoader.java, androidjnimain.cpp).
            // Flip that manifest line and this becomes a blocking wait.
            mainController.drainDbWork(250, MainController::DrainReason::Backgrounding);
        }
        else if (state == Qt::ApplicationActive && wasSuspended) {
            DIAG_DEBUG(APP, "main") << "App resumed from suspended state";
            wasSuspended = false;
            // The only resume-triggered check for both the app update and the HDS
            // scale-firmware catalog. Not user-initiated: honors the
            // auto-check-updates setting (see checkForSoftwareUpdates()).
            mainController.checkForSoftwareUpdates(false);

            // Prevents theme colors from falling back to defaults on wake
            settings.sync();

            // A fresh set of DE1 retries after resume (it may still be waking up).
            if (!de1Device.isConnected() && !de1Device.isConnecting()) {
                de1ReconnectAttempt = 0;
                if (!de1ReconnectTimer.isActive()) {
                    de1ReconnectTimer.start(500);  // Short delay to let BLE stack initialize
                }
            }

            // The user returning is a signal they want the scale back, even if it
            // was deliberately disconnected on DE1 sleep.
            scaleAutoReconnectSuppressed = false;
            if (physicalScale && physicalScale->isConnected()) {
                DIAG_DEBUG(SCALE, "main") << "App resumed - scale still connected";
            } else {
                bleManager.requestScaleReconnectRampRestart(QStringLiteral("App resumed"));
            }

            // Resume the refractometer reconnect only if the review-page hunt is on;
            // off the page hunt activation re-arms it. Same gate as screensaver exit.
            if (bleManager.isRefractometerHunt()
                && !bleManager.isRefractometerConnected()
                && !settings.savedRefractometerAddress().isEmpty()
                && !refractometerReconnectTimer.isActive()) {
                refractometerReconnectAttempt = 0;
                refractometerReconnectTimer.start(reconnectDelays[0]);
                bleManager.refractometerDebug(QStringLiteral("App resumed - resuming the reconnect sequence"),
                                              QStringLiteral("main"));
            }

            batteryManager.checkBattery();
        }
    });

    // Pause BLE scan-reconnect loops while the screensaver is showing.
    //
    // With a saved-but-absent scale (or refractometer), the timers run 60 s
    // passive scans indefinitely, each parking the radio for the discovery
    // timeout (15 s, BLEManager::setLowEnergyDiscoveryTimeout), contending with
    // the DE1 keepalive. Issue #1309 hypothesised this as a contributing factor
    // to a P80X DE1 wedge: ~7 h of scale-absent scans during screensaver before
    // an MMR keepalive write timed out. Root cause isn't proven.
    //
    // The screensaver doesn't suspend the app (still Qt::ApplicationActive), so
    // applicationStateChanged doesn't catch it. Stopping alone does not hold the
    // scale timer (a failing scan re-arms it), so its tick and scaleRetryNeeded
    // check the flag too.
    QObject::connect(&screensaverManager, &ScreensaverVideoManager::screensaverActiveChanged,
                     &de1Device, [&screensaverManager, &de1Device]() {
        de1Device.setAppAsleep(screensaverManager.screensaverActive());
    });
    QObject::connect(&screensaverManager, &ScreensaverVideoManager::screensaverActiveChanged,
                     handlerScope.get(), [&screensaverManager, &bleManager, &settings,
                      &scaleReconnectTimer, &reconnectDelays, scaleRampRunsUnderScreensaver,
                      &physicalScale,
                      &refractometerReconnectTimer, &refractometerReconnectAttempt]() {
        const bool active = screensaverManager.screensaverActive();
        // Covers a scale still mid-handshake when the screensaver starts, and on
        // exit lights a display held off by a connect under the screensaver.
        if (physicalScale) {
            const bool wasHeld = physicalScale->displayHeldOff();
            physicalScale->setDisplayHeldOff(active);
            if (!active && wasHeld && physicalScale->isConnected())
                physicalScale->wake();
        }
        if (active) {
            if (scaleReconnectTimer.isActive() && !scaleRampRunsUnderScreensaver()) {
                DIAG_DEBUG(SCALE, "main") << "Screensaver entered - pausing scale reconnect loop";
                scaleReconnectTimer.stop();
            }
            if (refractometerReconnectTimer.isActive()) {
                bleManager.refractometerDebug(QStringLiteral("Screensaver entered - pausing the reconnect loop"),
                                              QStringLiteral("main"));
                refractometerReconnectTimer.stop();
            }
            return;
        }

        // Deliberately NOT clearing scaleAutoReconnectSuppressed: a glance at the
        // tablet isn't switching back from another app; DE1 sleep manages it.
        bleManager.requestScaleReconnectRampRestart(QStringLiteral("Screensaver exited"));

        // Same gate as the app-resume path: off the review page the tick only stops itself.
        if (bleManager.isRefractometerHunt()
            && !bleManager.isRefractometerConnected()
            && !settings.savedRefractometerAddress().isEmpty()
            && !refractometerReconnectTimer.isActive()) {
            refractometerReconnectAttempt = 0;
            refractometerReconnectTimer.start(reconnectDelays[0]);
            bleManager.refractometerDebug(QStringLiteral("Screensaver exited - resuming the reconnect sequence"),
                                          QStringLiteral("main"));
        }
    });

    // Manage scale power state when the DE1 sleeps/wakes. This is the only
    // place a DE1 sleep touches the scale, whatever started it (app, GHC,
    // MCP, REST, MQTT) — all of them land here as a Sleep phase.
    //   keepScaleOn=true (default): LCD off. BT stays connected and wake()
    //     restores the LCD. WiFi holds the WS closed so the tablet's radio can
    //     park (Android power-save kills it anyway, and the HDS then reaps the
    //     session), and checks in instead, since the HDS powers itself off after
    //     15 min with no client. DecentScaleWifi::onConnected's "display on"
    //     restores its LCD on the wake reconnect.
    //   keepScaleOn=false: sleep(), then drop the link once the write completes
    //     (de1app's default for battery-only scales).
    // de1EverAwake/wasInSleep: see "DE1-phase tracking flags".
    QObject::connect(&machineState, &MachineState::phaseChanged, handlerScope.get(),
                     [&physicalScale, &machineState, &settings, &de1EverAwake,
                      &wasInSleep, &scaleLcdRestorePending, &bleManager,
                      &scaleAutoReconnectSuppressed, &scaleReconnectTimer]() {
        auto phase = machineState.phase();
        if (phase == MachineState::Phase::Disconnected) {
            // wasInSleep survives: a link that drops while asleep can reconnect
            // still asleep, and the eventual wake must still clear
            // scaleAutoReconnectSuppressed below.
            de1EverAwake = false;
        } else if (phase == MachineState::Phase::Sleep) {
            // Not a real sleep if the DE1 was never awake (initial connect while
            // sleeping): no wake actions for a sleep that never happened.
            if (!de1EverAwake)
                return;
            wasInSleep = true;
            // Released by the wake branch below; see scaleAutoReconnectSuppressed.
            const auto holdReconnectUntilWake = [&]() {
                scaleAutoReconnectSuppressed = true;
                scaleReconnectTimer.stop();
                bleManager.cancelScaleReconnectAttempt();
            };
            auto* wifi = qobject_cast<DecentScaleWifi*>(physicalScale.get());
            if (wifi && settings.keepScaleOn()) {
                // Also when the WS had already dropped: nothing reconnects it
                // until wake, so it needs the check-ins as much as a live one.
                const bool wasConnected = wifi->isConnected();
                if (wasConnected) {
                    DIAG_DEBUG(SCALE, "main") << "DE1 sleep + WiFi scale - closing WS for the sleep interval";
                    wifi->disableLcd();
                } else {
                    bleManager.scaleInfo(QStringLiteral(
                        "Scale reconnect held until the DE1 wakes"), QStringLiteral("main"));
                }
                holdReconnectUntilWake();
                wifi->disconnectFromScale();
                wifi->beginSleepKeepAwake(/*checkInNow=*/!wasConnected);
            } else if (physicalScale && physicalScale->isConnected()) {
                if (settings.keepScaleOn()) {
                    DIAG_DEBUG(SCALE, "main") << "DE1 going to sleep - disabling scale LCD (keepScaleOn=true)";
                    physicalScale->disableLcd();
                    // The BLE radio doesn't have WiFi's idle-park pathology.
                    // See scaleLcdRestorePending for why this is tracked.
                    scaleLcdRestorePending = true;
                } else {
                    DIAG_DEBUG(SCALE, "main") << "DE1 going to sleep - putting scale to sleep and disconnecting (keepScaleOn=false)";
                    holdReconnectUntilWake();
                    QObject::connect(physicalScale.get(), &ScaleDevice::sleepCompleted,
                                     physicalScale.get(),
                                     [scale = physicalScale.get()]() {
                                         if (scale) scale->disconnectFromScale();
                                     },
                                     Qt::SingleShotConnection);
                    physicalScale->sleep();
                }
            }
        } else {
            // Fire the wake actions once, on the first non-Sleep phase: the DE1
            // usually wakes into Heating or Ready and may never reach Idle.
            if (wasInSleep) {
                wasInSleep = false;
                if (physicalScale)
                    physicalScale->setDisplayHeldOff(false);
                // Also ended by the reconnect below; ended here too for the
                // case where no reconnect is armed.
                if (auto* wifi = qobject_cast<DecentScaleWifi*>(physicalScale.get()))
                    wifi->endSleepKeepAwake();
                if (physicalScale && physicalScale->isConnected()
                    && !scaleAutoReconnectSuppressed) {
                    // BT keepScaleOn=true: stayed connected through DE1 sleep.
                    // (WiFi closes the WS and takes the next branch.)
                    DIAG_DEBUG(SCALE, "main") << "DE1 woke up - waking scale LCD";
                    physicalScale->wake();
                    scaleLcdRestorePending = false;
                } else if (scaleAutoReconnectSuppressed
                           && !settings.scaleAddress().isEmpty()) {
                    // The sleep branch held the reconnect; release it. A fresh
                    // reconnect's onConnected() sends `display on` itself.
                    scaleAutoReconnectSuppressed = false;
                    // Short first attempt on this path only: the sleep check-ins
                    // kept a WiFi scale awake, and a powered-off BT scale fails
                    // fast into the normal backoff.
                    constexpr int kWakeReconnectFirstAttemptMs = 200;
                    bleManager.requestScaleReconnectRampRestart(
                        QStringLiteral("DE1 woke up"), kWakeReconnectFirstAttemptMs);
                } else {
                    // Mid-reconnect (BT link dropped during sleep) or app-resume
                    // already cleared the suppression flag. Leave
                    // scaleLcdRestorePending so connectedChanged restores the LCD.
                    DIAG_DEBUG(SCALE, "main") << "DE1 woke up - no immediate wake action"
                             << "(physicalScale=" << (physicalScale ? "yes" : "no")
                             << "connected=" << (physicalScale && physicalScale->isConnected())
                             << "suppressed=" << scaleAutoReconnectSuppressed
                             << "lcdRestorePending=" << scaleLcdRestorePending << ")";

                    // …but a DE1 wake says the user is back, so restart the ramp
                    // from the top — only if the ladder is running: it is
                    // deliberately stopped under the screensaver, and a wake
                    // behind it should not resurrect it.
                    if (scaleReconnectTimer.isActive()) {
                        bleManager.requestScaleReconnectRampRestart(
                            QStringLiteral("DE1 woke up"));
                    }
                }
            }
            de1EverAwake = true;
        }
    });

    // Cleanup on exit
    QObject::connect(&app, &QCoreApplication::aboutToQuit, [&accessibilityManager, &batteryManager, &de1Device, &de1ReconnectTimer, &physicalScale, &engine, &weightThread, &relayClient, &machineStatusSnapshot, &mainController, &scaleReconnectTimer, &bleManager, &shotHistoryExporter, &settings]() {
        DIAG_DEBUG(APP, "main") << "Application exiting - shutting down devices";

        // So the Home Screen widget doesn't keep showing the last live state.
        machineStatusSnapshot.publishDisconnected();

        // Stop screen capture FIRST: if it fires during the BLE drain wait below,
        // grabWindow() can deadlock against a stopping render thread (especially
        // Android/Samsung A8). shutdown(), not setEnabled(false), which is a no-op
        // when already disabled and closes the socket asynchronously.
        relayClient.shutdown();

        // Prevents the screensaver activating. Qt.quit() does NOT trigger
        // ApplicationWindow.onClosing, so this covers all exit paths.
        if (!engine.rootObjects().isEmpty()) {
            engine.rootObjects().constFirst()->setProperty("shuttingDown", true);
        }

        // Before BLE shutdown; pending SOW commands are no longer needed.
        weightThread.quit();
        weightThread.wait(1000);

        bool needBleWait = false;

        // transport() is null in simulation mode while de1Device.isConnected() is
        // true, so gate the drain wait on a real transport, or every sim quit trips
        // the safety-net timeout with a misleading warning.
        auto* de1Transport = de1Device.transport();
        const bool de1TransportConnected = de1Transport && de1Transport->isConnected();

        // More reliable than QML onClosing on mobile.
        if (de1Device.isConnected()) {
            DIAG_DEBUG(DE1, "main") << "Sending DE1 to sleep on app exit";
            de1Device.goToSleep();
            needBleWait = de1TransportConnected;
        }

        // "Keep scale on" covers quitting the app too (#1981): display off, as when
        // the DE1 sleeps, but the scale stays on. The display write has no completion
        // signal of its own, so on BLE the wait below holds for the shared GATT queue
        // to drain. A WiFi scale's command is a socket write, not queued there.
        const bool scaleConnected = physicalScale && physicalScale->isConnected();
        const bool sleepScaleOnExit = scaleConnected && !settings.keepScaleOn();
        bool waitForGattQueue = false;
        if (sleepScaleOnExit) {
            DIAG_DEBUG(SCALE, "main") << "Sending physical scale to sleep on app exit";
            needBleWait = true;
        } else if (scaleConnected) {
            DIAG_DEBUG(SCALE, "main") << "Turning the scale display off on app exit (keep scale on)";
            physicalScale->disableLcd();
            const BleGattQueue& gatt = BleGattQueue::instance();
            waitForGattQueue = gatt.isBusy() || gatt.pendingCount() > 0;
            needBleWait = needBleWait || waitForGattQueue;
        }

        // IMPORTANT: Ensure charger is ON before exiting, unless the user switched
        // USB Charger off (matches de1app's app_exit).
        //
        // BEFORE the drain wait: the posted write needs one event-loop turn, and
        // after the wait a quiet quit may have none, so de1Device.disconnect()
        // would forget() it unissued — the tablet-dies-overnight case.
        batteryManager.ensureChargerOn();

        // Every write this exit issued must finish, not just the DE1's.
        if (needBleWait) {
            QEventLoop waitLoop;
            bool de1Done = !de1TransportConnected;
            bool de1Delivered = !de1TransportConnected;
            bool scaleDone = !sleepScaleOnExit && !waitForGattQueue;
            const auto quitWhenAllDone = [&]() {
                if (de1Done && scaleDone) waitLoop.quit();
            };
            int timeoutMs = 1500;

            if (de1TransportConnected) {
                QObject::connect(de1Transport, &DE1Transport::queueDrained,
                                 &waitLoop, [&]() { de1Done = de1Delivered = true; quitWhenAllDone(); });
                QObject::connect(de1Transport, &DE1Transport::disconnected,
                                 &waitLoop, [&]() { de1Done = true; quitWhenAllDone(); });
                timeoutMs = 2000;
            }

            if (waitForGattQueue) {
                QObject::connect(&BleGattQueue::instance(), &BleGattQueue::drained,
                                 &waitLoop, [&]() { scaleDone = true; quitWhenAllDone(); });
            }

            if (sleepScaleOnExit) {
                QObject::connect(physicalScale.get(), &ScaleDevice::sleepCompleted,
                                 &waitLoop, [&]() { scaleDone = true; quitWhenAllDone(); });
                physicalScale->sleep();
            }

            DIAG_DEBUG(BLUETOOTH, "main") << "Waiting for BLE queue to drain before exit...";
            QTimer::singleShot(timeoutMs, &waitLoop, [&]() { waitLoop.quit(); });
            if (!(de1Done && scaleDone))  // a source can finish synchronously above
                waitLoop.exec();

            const bool drained = de1Delivered && scaleDone;
            if (drained)
                DIAG_DEBUG(BLUETOOTH, "main") << "BLE queue drained successfully, exiting.";
            else
                DIAG_WARN(BLUETOOTH, "main") << "BLE queue drain timed out after" << timeoutMs << "ms — sleep command may not have been delivered.";
        }

        // Neutralize auto-reconnect before BLE disconnect: otherwise
        // de1Device.disconnect() schedules a 5s QTimer that survives stack
        // unwinding and hangs the event dispatcher on Android.
        //
        // Do NOT use the wildcard QObject::disconnect(&de1Device, nullptr,
        // nullptr, nullptr): de1Device is a QML singleton the engine tracks, and
        // the wildcard form takes receiver locks in a different order, which on
        // Android shutdown hard-deadlocks the main thread (#877).
        de1ReconnectTimer.stop();
        QObject::disconnect(&de1Device, &DE1Device::connectedChanged, nullptr, nullptr);
        scaleReconnectTimer.stop();
        // The scale disconnect below asks for the reconnect ramp, which would restart the timer.
        QObject::disconnect(&bleManager, &BLEManager::scaleReconnectRampRestartRequested, nullptr, nullptr);

        // Let the database write workers finish before the storages are
        // destroyed, or ~SerialDbWorker discards a write queued just before quit.
        //
        // Placed HERE because:
        //  - It pumps events, so every reconnect ladder must be disarmed first,
        //    or a tick inside the drain starts a BLE scan just before the
        //    disconnect below.
        //  - The BLE waits above use a link about to go away; the database is
        //    local and loses nothing by waiting.
        //
        // ExcludeUserInputEvents because a second tap on Quit inside this loop
        // reaches QCoreApplication::exit(), which exits EVERY loop in
        // data->eventLoops (qcoreapplication.cpp:1547-1556), abandoning the drain.
        //
        // Bounded: Android kills a process that lingers on quit.
        mainController.drainDbWork();

        // A drained write may have just spawned an export thread, and the exporter
        // is destroyed BEFORE MainController at scope exit (each export thread
        // starts with `if (*destroyed) return;`), so the exported JSON would stay
        // stale silently.
        {
            QElapsedTimer waited;
            waited.start();
            while (!shotHistoryExporter.isExportWorkIdle() && waited.elapsed() < 750)
                QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 20);
            if (!shotHistoryExporter.isExportWorkIdle())
                STORAGE_WARN_STDERR("Export", QStringLiteral(
                    "shot export threads still running at exit - the exported JSON for a "
                    "just-edited shot may be stale"));
        }

        // Release GATT cleanly: if the app is later force-killed, Android keeps the
        // stale connection, which on Samsung can block reconnecting until reboot.
        de1Device.disconnect();
        if (physicalScale) {
            physicalScale->disconnectFromScale();
        }

        // No nulling of QML-visible objects here: objects QML reads are declared
        // above `engine` and outlive it (`refractometer`, `flowCalibrationModel`,
        // `ghcSimulator`). A singleton has NO self-nulling mechanism, so for it
        // declaration order is the whole of the safety. An object declared after
        // the engine needs its C++ holders to use a QPointer
        // (BLEManager::m_refractometerDevice) or to null it out before it dies,
        // as `de1SimulatorPtr` gets after app.exec().

        // Prevents an iOS crash (SIGBUS) where accessibility syncs with
        // already-destroyed QML items during exit
        QAccessible::setActive(false);

        // Stop TTS before other cleanup: races with Android's hwuiTask thread
        accessibilityManager.shutdown();
    });

    int result = app.exec();

    // Sever the main() signal handlers (see `handlerScope`) ahead of
    // ~QQmlApplicationEngine, which can still re-enter C++ setters that emit
    // into those lambdas.
    handlerScope.reset();

    // Not a signal connection, so handlerScope cannot reach it: de1SimulatorPtr
    // dies before de1Device, which holds a RAW DE1Simulator*. (The simulated
    // scale is held via QPointer in MachineState and ShotTimingController.)
    de1Device.setSimulator(nullptr);

    // Crashes during C++ runtime destruction are not actionable and shouldn't
    // prompt bug reports
    CrashHandler::uninstall();

    // Must be after CrashHandler (reverse of installation order).
    AsyncLogger::uninstall();

    return result;
}
