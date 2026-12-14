#include "accessibilitymanager.h"
#include "accessibilitytext.h"
#include "translationmanager.h"
#include "settings.h"
#include <QDebug>
#include <QCoreApplication>
#include <QLocale>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QWindow>

#ifndef QT_NO_ACCESSIBILITY
#include <QAccessible>
#endif

#include "core/accessibilitylogging.h"
#include "core/screenreaderprobe.h"

std::atomic<int> AccessibilityManager::s_instanceCount{0};

AccessibilityManager::AccessibilityManager(QObject *parent)
    : QObject(parent)
{
    // Builds 3574 and 3575 had two, and this counter named the second: with a
    // defaulted `parent`, Qt tests is_default_constructible before create()
    // (qqmlprivate.h:195-198), chose `new T` (:212), and QML talked to its own
    // orphan with its own QTextToSpeech. Closed by AccessibilityManagerForeign
    // (contextsingletons_qml.h); docs/CLAUDE_MD/QML_GOTCHAS.md has the account.
    // Kept as a silent regression guard, unlike the #582 diagnostics.
    //
    // Never decremented: the production object lives for the process. The
    // TestSkipAudioInit constructor does not increment, since tests build many.
    const int instanceOrdinal = ++s_instanceCount;
    if (instanceOrdinal > 1) {
        A11Y_WARN_STDERR("Lifetime",
            QStringLiteral("instance %1 constructed — the app owns exactly one (main.cpp, "
                           "handed to QML through AccessibilityManagerForeign). This one "
                           "builds a second TTS "
                           "engine that QML will never reach. The known cause was a "
                           "default-constructible QML_SINGLETON letting Qt build its own "
                           "(see QML_GOTCHAS.md); check that first.")
                .arg(instanceOrdinal));
    }

    loadSettings();
    initTts();
    if (m_enabled && m_tickEnabled)
        initTickSound();
    // Not accessibility-gated; pre-loaded or the first capture plays nothing
    // while the sound is still loading.
    initDingSound();
}

#ifdef DECENZA_TESTING
AccessibilityManager::AccessibilityManager(TestSkipAudioInit, QObject *parent)
    : QObject(parent)
{
    // No loadSettings(), so tests don't inherit what the dev machine persisted.
}
#endif

AccessibilityManager::~AccessibilityManager()
{
    // Don't call m_tts->stop() here - it causes race conditions with Android TTS
}

void AccessibilityManager::shutdown()
{
    if (m_shuttingDown) return;
    m_shuttingDown = true;

    A11Y_LOG_STDERR("Lifetime", QStringLiteral("shutting down"));

    if (m_tts) {
        disconnect(m_tts, nullptr, this, nullptr);

        // Stopping only while speaking minimizes the window for race conditions.
        if (m_tts->state() == QTextToSpeech::Speaking ||
            m_tts->state() == QTextToSpeech::Synthesizing) {
            m_tts->stop();
        }

        m_tts = nullptr;
    }

    for (int i = 0; i < 4; i++) {
        if (m_tickSounds[i]) {
            m_tickSounds[i]->stop();
            m_tickSounds[i] = nullptr;
        }
    }
}

void AccessibilityManager::loadSettings()
{
    m_enabled = m_settings.value("accessibility/enabled", false).toBool();
    m_ttsEnabled = m_settings.value("accessibility/ttsEnabled", true).toBool();
    m_tickEnabled = m_settings.value("accessibility/tickEnabled", true).toBool();
    m_tickSoundIndex = m_settings.value("accessibility/tickSoundIndex", 1).toInt();
    m_tickVolume = m_settings.value("accessibility/tickVolume", 100).toInt();

    m_extractionAnnouncementsEnabled = m_settings.value("accessibility/extractionAnnouncementsEnabled", true).toBool();
    m_extractionAnnouncementInterval = m_settings.value("accessibility/extractionAnnouncementInterval", 5).toInt();
    m_extractionAnnouncementMode = m_settings.value("accessibility/extractionAnnouncementMode", "both").toString();
}

void AccessibilityManager::saveSettings()
{
    m_settings.setValue("accessibility/enabled", m_enabled);
    m_settings.setValue("accessibility/ttsEnabled", m_ttsEnabled);
    m_settings.setValue("accessibility/tickEnabled", m_tickEnabled);
    m_settings.setValue("accessibility/tickSoundIndex", m_tickSoundIndex);
    m_settings.setValue("accessibility/tickVolume", m_tickVolume);

    m_settings.setValue("accessibility/extractionAnnouncementsEnabled", m_extractionAnnouncementsEnabled);
    m_settings.setValue("accessibility/extractionAnnouncementInterval", m_extractionAnnouncementInterval);
    m_settings.setValue("accessibility/extractionAnnouncementMode", m_extractionAnnouncementMode);

    m_settings.sync();
}

void AccessibilityManager::initTts()
{
    // A second run would leak the first QTextToSpeech AND leave its stateChanged
    // handler connected, so every Ready would run onLanguageChanged() twice.
    //
    // Session 2026-08-30T14:05:45 on the SM-X210 shows the block twice, at
    // 0.908 s and 2.034 s. WHO calls it twice is not established; the warning
    // is there to name the second caller in the next log.
    if (m_tts) {
        A11Y_WARN_STDERR("Tts",
            QStringLiteral("initTts() called again — TTS is already initialised; ignoring. "
                           "The first call built the engine and connected its stateChanged "
                           "handler."));
        return;
    }

    auto engines = QTextToSpeech::availableEngines();
    A11Y_LOG_STDERR("Tts", QStringLiteral("available engines: %1").arg(engines.join(u", ")));

    // "android" delegates to the user's system TTS engine and voice.
#ifdef Q_OS_ANDROID
    if (engines.contains("android")) {
        m_tts = new QTextToSpeech("android", this);
        A11Y_LOG_STDERR("Tts", QStringLiteral("using Android system TTS"));
    } else {
        m_tts = new QTextToSpeech(this);
    }
#else
    m_tts = new QTextToSpeech(this);
#endif

    connect(m_tts, &QTextToSpeech::stateChanged, this, [this](QTextToSpeech::State state) {
        A11Y_LOG_STDERR("Tts", QStringLiteral("state changed: %1").arg(int(state)));
        if (state == QTextToSpeech::Error) {
            A11Y_WARN_STDERR("Tts", QStringLiteral("error: %1").arg(m_tts->errorString()));
        } else if (state == QTextToSpeech::Ready) {
            A11Y_LOG_STDERR("Tts", QStringLiteral("ready"));
            if (m_translationManager) {
                onLanguageChanged();
            }
        }
    });
}

void AccessibilityManager::initTickSound()
{
    if (m_tickSounds[0])
        return;

    qreal vol = m_tickVolume / 100.0;
    for (int i = 0; i < 4; i++) {
        m_tickSounds[i] = new QSoundEffect(this);
        m_tickSounds[i]->setSource(QUrl(QString("qrc:/sounds/frameclick%1.wav").arg(i + 1)));
        m_tickSounds[i]->setVolume(vol);
    }
}

void AccessibilityManager::initDingSound()
{
    if (m_dingSound)
        return;
    // Independent of the tick volume: a general UI cue.
    m_dingSound = new QSoundEffect(this);
    m_dingSound->setSource(QUrl("qrc:/sounds/ding.wav"));
    m_dingSound->setVolume(0.9);
}

void AccessibilityManager::playCaptureDing()
{
    if (m_shuttingDown) return;
    initDingSound();
    if (m_dingSound && m_dingSound->status() == QSoundEffect::Ready)
        m_dingSound->play();
}

void AccessibilityManager::setEnabled(bool enabled)
{
    setEnabledImpl(enabled, /*announce=*/true);
}

void AccessibilityManager::setEnabledImpl(bool enabled, bool announce)
{
    if (m_shuttingDown || m_enabled == enabled) return;
    m_enabled = enabled;
    saveSettings();
    emit enabledChanged();

    A11Y_LOG_STDERR("Settings",
        QStringLiteral("accessibility %1").arg(m_enabled ? u"enabled" : u"disabled"));

    if (!announce) return;

    // Not announce(): "Accessibility disabled" must play with m_enabled now false.
    routeAnnouncement(m_enabled ? QStringLiteral("Accessibility enabled")
                                : QStringLiteral("Accessibility disabled"),
                      /*interrupt=*/false);
}

void AccessibilityManager::setTtsEnabled(bool enabled)
{
    if (m_ttsEnabled == enabled) return;
    m_ttsEnabled = enabled;
    saveSettings();
    emit ttsEnabledChanged();
}

void AccessibilityManager::setTickEnabled(bool enabled)
{
    if (m_tickEnabled == enabled) return;
    m_tickEnabled = enabled;
    saveSettings();
    emit tickEnabledChanged();
}

void AccessibilityManager::setTickSoundIndex(int index)
{
    index = qBound(1, index, 4);
    if (m_tickSoundIndex == index) return;
    m_tickSoundIndex = index;
    saveSettings();
    emit tickSoundIndexChanged();

    initTickSound();

    int idx = index - 1;
    if (idx >= 0 && idx < 4 && m_tickSounds[idx] && m_tickSounds[idx]->status() == QSoundEffect::Ready) {
        m_tickSounds[idx]->play();
    }
}

void AccessibilityManager::setTickVolume(int volume)
{
    volume = qBound(0, volume, 100);
    if (m_tickVolume == volume) return;
    m_tickVolume = volume;
    saveSettings();
    emit tickVolumeChanged();

    initTickSound();

    qreal vol = volume / 100.0;
    for (int i = 0; i < 4; i++) {
        if (m_tickSounds[i]) {
            m_tickSounds[i]->setVolume(vol);
        }
    }

    playTick();
}

void AccessibilityManager::setLastAnnouncedItem(QObject* item)
{
    if (m_lastAnnouncedItem == item) return;
    m_lastAnnouncedItem = item;
    emit lastAnnouncedItemChanged();
}

void AccessibilityManager::setExtractionAnnouncementsEnabled(bool enabled)
{
    if (m_extractionAnnouncementsEnabled == enabled) return;
    m_extractionAnnouncementsEnabled = enabled;
    saveSettings();
    emit extractionAnnouncementsEnabledChanged();
}

void AccessibilityManager::setExtractionAnnouncementInterval(int seconds)
{
    seconds = qBound(5, seconds, 30);
    if (m_extractionAnnouncementInterval == seconds) return;
    m_extractionAnnouncementInterval = seconds;
    saveSettings();
    emit extractionAnnouncementIntervalChanged();
}

void AccessibilityManager::setExtractionAnnouncementMode(const QString& mode)
{
    QString validMode = mode;
    if (mode != "timed" && mode != "milestones_only" && mode != "both") {
        validMode = "both";
    }
    if (m_extractionAnnouncementMode == validMode) return;
    m_extractionAnnouncementMode = validMode;
    saveSettings();
    emit extractionAnnouncementModeChanged();
}

// Announcement text often contains user-entered content (bean brand, profile
// name, grinder model), so logs get a short preview.
static QString a11yLogPreview(const QString& text)
{
    constexpr int kMax = 40;
    if (text.size() <= kMax) return text;
    return text.left(kMax) + "...";
}

void AccessibilityManager::routeAnnouncement(const QString& text, bool interrupt)
{
    if (m_shuttingDown) return;

    const bool screenReader = isScreenReaderActive();
    const QString preview = a11yLogPreview(text);

    if (screenReader) {
        // No TTS even if ttsEnabled, so it never overlaps TalkBack / VoiceOver.
        dispatchPlatformAnnouncement(text, interrupt);
        A11Y_INFO_STDERR("Route", QStringLiteral("path=platform source=%1 len=%2 preview=%3")
                                      .arg(screenReaderSourceName()).arg(text.size()).arg(preview));
        return;
    }

    if (m_ttsEnabled) {
        // Not gated on m_tts: tests override the virtual and need it called with
        // m_tts null (TestSkipAudioInit).
        dispatchTtsAnnouncement(text, interrupt);
        A11Y_INFO_STDERR("Route", QStringLiteral("path=tts isActive=false len=%1 preview=%2")
                                      .arg(text.size()).arg(preview));
        return;
    }

    A11Y_INFO_STDERR("Route", QStringLiteral("path=silent isActive=false ttsEnabled=%1 len=%2")
                                  .arg(m_ttsEnabled).arg(text.size()));
}

void AccessibilityManager::announce(const QString& text, bool interrupt)
{
    if (!m_enabled) return;
    routeAnnouncement(text, interrupt);
}

void AccessibilityManager::announceCoaching(const QString& text, bool interrupt)
{
    // Its own opt-in is Settings.app.steamCoachAudioEnabled, gated at the
    // emitter. routeAnnouncement() would re-gate on m_ttsEnabled, so its
    // screen-reader rule is repeated here.
    if (m_shuttingDown) return;
    const QString preview = a11yLogPreview(text);
    if (isScreenReaderActive()) {
        dispatchPlatformAnnouncement(text, interrupt);
        A11Y_INFO_STDERR("Route", QStringLiteral("path=platform coaching=true source=%1 len=%2 preview=%3")
                                      .arg(screenReaderSourceName()).arg(text.size()).arg(preview));
        return;
    }
    dispatchTtsAnnouncement(text, interrupt);
    A11Y_INFO_STDERR("Route", QStringLiteral("path=tts coaching=true len=%1 preview=%2")
                                  .arg(text.size()).arg(preview));
}

QString AccessibilityManager::screenReaderSourceName() const
{
    // "qt-fallback" means QAccessible::isActive(), which reports ATTACHMENT, not
    // speech — the thing that left this app silent, and known wrong on Linux. A
    // silence report with source=qt-fallback has its cause, not a clue.
    return m_screenReaderSource == ScreenReaderSource::PlatformProbe
               ? QStringLiteral("platform-probe")
               : QStringLiteral("qt-fallback");
}

bool AccessibilityManager::isScreenReaderActive() const
{
#ifndef QT_NO_ACCESSIBILITY
    // A reader RUNNING and an assistive client ATTACHED are different questions;
    // see screenreaderprobe.h.
    const std::optional<bool> platform = decenzaPlatformScreenReaderActive();
    m_screenReaderSource = platform ? ScreenReaderSource::PlatformProbe
                                    : ScreenReaderSource::Fallback;
    return decenzaResolveScreenReaderActive(platform, QAccessible::isActive());
#else
    return false;
#endif
}

void AccessibilityManager::dispatchPlatformAnnouncement(const QString& text, bool assertive)
{
#ifndef QT_NO_ACCESSIBILITY
    // The focused window, so AT-SPI / Narrator associate the event with the
    // active UIA tree. The scan is only a fallback: debug builds open
    // GHCSimulatorWindow as a separate top-level, so first-match can be wrong.
    QQuickWindow* target = qobject_cast<QQuickWindow*>(QGuiApplication::focusWindow());
    if (!target) {
        const auto windows = QGuiApplication::topLevelWindows();
        for (QWindow* w : windows) {
            if (auto* qw = qobject_cast<QQuickWindow*>(w)) {
                target = qw;
                break;
            }
        }
    }

    if (!target) {
        // INFO: the case most likely to be reported as a "missed announcement".
        A11Y_INFO_STDERR("Route", QStringLiteral("announce path=dropped reason=no-window len=%1")
                                      .arg(text.size()));
        return;
    }

    QAccessibleAnnouncementEvent event(target, text);
    event.setPoliteness(assertive ? QAccessible::AnnouncementPoliteness::Assertive
                                  : QAccessible::AnnouncementPoliteness::Polite);
    QAccessible::updateAccessibility(&event);
#else
    Q_UNUSED(text);
    Q_UNUSED(assertive);
#endif
}

void AccessibilityManager::dispatchTtsAnnouncement(const QString& text, bool interrupt)
{
    // A queued announcement can arrive between m_shuttingDown=true and
    // m_tts=nullptr inside shutdown().
    if (m_shuttingDown || !m_tts) return;
    if (interrupt) {
        m_tts->stop();
    }
    m_tts->say(text);
}

void AccessibilityManager::announceLabel(const QString& text)
{
    if (m_shuttingDown || !m_enabled) return;

    // TalkBack/VoiceOver handle their own prosody.
    if (isScreenReaderActive()) {
        dispatchPlatformAnnouncement(text, /*assertive=*/false);
        A11Y_INFO_STDERR("Route", QStringLiteral("announceLabel path=platform source=%1 len=%2 preview=%3")
                                      .arg(screenReaderSourceName()).arg(text.size()).arg(a11yLogPreview(text)));
        return;
    }

    if (!m_ttsEnabled) return;

    if (m_tts) {
        double originalPitch = m_tts->pitch();
        double originalRate = m_tts->rate();
        m_tts->setPitch(-0.3);
        m_tts->setRate(0.2);
        m_tts->say(text);
        // QTextToSpeech queues the settings, so restoring here applies to the
        // next say(), not the in-flight one.
        m_tts->setPitch(originalPitch);
        m_tts->setRate(originalRate);
    } else {
        // m_tts is only null in tests (TestSkipAudioInit), which assert the TTS
        // path through this override.
        dispatchTtsAnnouncement(text, /*interrupt=*/false);
    }
    A11Y_INFO_STDERR("Route", QStringLiteral("announceLabel path=tts isActive=false len=%1 preview=%2")
                                  .arg(text.size()).arg(a11yLogPreview(text)));
}

void AccessibilityManager::playTick()
{
    if (m_shuttingDown || !m_enabled || !m_tickEnabled) return;

    initTickSound();

    int idx = m_tickSoundIndex - 1;
    if (idx >= 0 && idx < 4 && m_tickSounds[idx] && m_tickSounds[idx]->status() == QSoundEffect::Ready) {
        m_tickSounds[idx]->play();
    }
}

QString AccessibilityManager::cleanForSpeech(const QString &text) const
{
    return AccessibilityText::cleanForSpeech(text);
}

void AccessibilityManager::toggleEnabled()
{
    if (m_shuttingDown) return;

    // One Assertive announcement: TalkBack would otherwise hear Polite +
    // Assertive back to back, as nothing cancels between
    // QAccessibleAnnouncementEvent dispatches.
    setEnabledImpl(!m_enabled, /*announce=*/false);
    routeAnnouncement(m_enabled ? QStringLiteral("Accessibility enabled")
                                : QStringLiteral("Accessibility disabled"),
                      /*interrupt=*/true);
}

void AccessibilityManager::setTranslationManager(TranslationManager* translationManager)
{
    if (m_translationManager) {
        disconnect(m_translationManager, nullptr, this, nullptr);
    }

    m_translationManager = translationManager;

    if (m_translationManager) {
        connect(m_translationManager, &TranslationManager::currentLanguageChanged,
                this, &AccessibilityManager::onLanguageChanged);

        onLanguageChanged();
    }
}

void AccessibilityManager::onLanguageChanged()
{
    if (!m_tts || !m_translationManager) return;

    if (m_tts->state() != QTextToSpeech::Ready) {
        A11Y_LOG_STDERR("Tts", QStringLiteral("not ready yet, skipping locale update"));
        return;
    }

    QString langCode = m_translationManager->currentLanguage();
    QLocale locale(langCode);

#ifdef Q_OS_ANDROID
    // Not availableLocales(): its Java getAvailableLocales() returns null on some
    // devices (e.g. Decent tablets), a fatal JNI abort C++ cannot catch. An
    // unsupported locale falls back to the system default.
    m_tts->setLocale(locale);
    A11Y_LOG_STDERR("Tts", QStringLiteral("locale set to %1 for language %2")
                               .arg(locale.name(), langCode));
#else
    QList<QLocale> availableLocales = m_tts->availableLocales();
    if (availableLocales.isEmpty()) {
        A11Y_LOG_STDERR("Tts", QStringLiteral("no locales available — using system default"));
        return;
    }

    bool found = false;
    for (const QLocale& available : availableLocales) {
        if (available.language() == locale.language()) {
            m_tts->setLocale(available);
            A11Y_LOG_STDERR("Tts", QStringLiteral("locale set to %1 for language %2")
                                       .arg(available.name(), langCode));
            found = true;
            break;
        }
    }

    if (!found) {
        A11Y_LOG_STDERR("Tts", QStringLiteral("locale not available for %1 — using system default")
                                   .arg(langCode));
    }
#endif
}
