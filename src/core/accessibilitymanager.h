#ifndef ACCESSIBILITYMANAGER_H
#define ACCESSIBILITYMANAGER_H

#include <atomic>
#include <QObject>
#include <QPointer>
#include <QTextToSpeech>
#include <QSoundEffect>
#include "appsettings.h"

#ifndef QT_NO_ACCESSIBILITY
#include <QAccessible>
#endif

class TranslationManager;

class AccessibilityManager : public QObject
{
    Q_OBJECT

    // Registered to QML by AccessibilityManagerForeign (core/contextsingletons_qml.h), not by
    // macros on this class — see that struct, and docs/CLAUDE_MD/QML_GOTCHAS.md.
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(bool ttsEnabled READ ttsEnabled WRITE setTtsEnabled NOTIFY ttsEnabledChanged)
    Q_PROPERTY(bool tickEnabled READ tickEnabled WRITE setTickEnabled NOTIFY tickEnabledChanged)
    Q_PROPERTY(int tickSoundIndex READ tickSoundIndex WRITE setTickSoundIndex NOTIFY tickSoundIndexChanged)
    Q_PROPERTY(int tickVolume READ tickVolume WRITE setTickVolume NOTIFY tickVolumeChanged)
    Q_PROPERTY(QObject* lastAnnouncedItem READ lastAnnouncedItem WRITE setLastAnnouncedItem NOTIFY lastAnnouncedItemChanged)

    Q_PROPERTY(bool extractionAnnouncementsEnabled READ extractionAnnouncementsEnabled WRITE setExtractionAnnouncementsEnabled NOTIFY extractionAnnouncementsEnabledChanged)
    Q_PROPERTY(int extractionAnnouncementInterval READ extractionAnnouncementInterval WRITE setExtractionAnnouncementInterval NOTIFY extractionAnnouncementIntervalChanged)
    Q_PROPERTY(QString extractionAnnouncementMode READ extractionAnnouncementMode WRITE setExtractionAnnouncementMode NOTIFY extractionAnnouncementModeChanged)

public:
    explicit AccessibilityManager(QObject *parent = nullptr);
    ~AccessibilityManager();

#ifdef DECENZA_TESTING
    // Skips audio init: with no platform TTS engine the base ctor's stateChanged
    // handler emits qWarning("TTS error: ..."), banned by TESTING.md's
    // strict-warnings policy.
    enum class TestSkipAudioInit { SkipAudio };
    explicit AccessibilityManager(TestSkipAudioInit, QObject *parent = nullptr);
#endif

    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);

    bool ttsEnabled() const { return m_ttsEnabled; }
    void setTtsEnabled(bool enabled);

    bool tickEnabled() const { return m_tickEnabled; }
    void setTickEnabled(bool enabled);

    int tickSoundIndex() const { return m_tickSoundIndex; }
    void setTickSoundIndex(int index);

    int tickVolume() const { return m_tickVolume; }
    void setTickVolume(int volume);

    QObject* lastAnnouncedItem() const { return m_lastAnnouncedItem; }
    void setLastAnnouncedItem(QObject* item);

    bool extractionAnnouncementsEnabled() const { return m_extractionAnnouncementsEnabled; }
    void setExtractionAnnouncementsEnabled(bool enabled);

    int extractionAnnouncementInterval() const { return m_extractionAnnouncementInterval; }
    void setExtractionAnnouncementInterval(int seconds);

    QString extractionAnnouncementMode() const { return m_extractionAnnouncementMode; }
    void setExtractionAnnouncementMode(const QString& mode);

    Q_INVOKABLE void announce(const QString& text, bool interrupt = false);
    // Steam-coach voice. The user opted in through its own setting, so it bypasses
    // BOTH accessibility voice gates (m_enabled and m_ttsEnabled): a product
    // feature, not an accessibility cue.
    void announceCoaching(const QString& text, bool interrupt = false);
    Q_INVOKABLE void announceLabel(const QString& text);  // Lower pitch + faster rate for non-interactive text
    Q_INVOKABLE void playTick();
    // Weight auto-capture confirmation; ignores the accessibility-enabled gate,
    // being a general UI confirmation.
    Q_INVOKABLE void playCaptureDing();
    Q_INVOKABLE void toggleEnabled();  // For backdoor gesture

    // "88C" -> "88 degrees Celsius", "18g" -> "18 grams"; also strips profile-file
    // extensions and turns separators into spaces.
    Q_INVOKABLE QString cleanForSpeech(const QString &text) const;

    // Must be called before app shutdown to avoid TTS race conditions
    void shutdown();

    void setTranslationManager(TranslationManager* translationManager);

public slots:
    void onLanguageChanged();

signals:
    void enabledChanged();
    void ttsEnabledChanged();
    void tickEnabledChanged();
    void tickSoundIndexChanged();
    void tickVolumeChanged();
    void lastAnnouncedItemChanged();
    void extractionAnnouncementsEnabledChanged();
    void extractionAnnouncementIntervalChanged();
    void extractionAnnouncementModeChanged();

protected:
    // Test seams: tests override these to record calls without touching real
    // Qt accessibility / TTS state.
    virtual bool isScreenReaderActive() const;

    // Where isScreenReaderActive()'s last answer came from, for the route logging:
    // a `true` the platform CONFIRMED and one guessed from QAccessible::isActive()
    // are very different evidence. Linux still takes the fallback and is known
    // wrong there. A test overriding that virtual leaves this at Fallback.
    enum class ScreenReaderSource { Fallback, PlatformProbe };
    QString screenReaderSourceName() const;
    mutable ScreenReaderSource m_screenReaderSource = ScreenReaderSource::Fallback;
    virtual void dispatchPlatformAnnouncement(const QString& text, bool assertive);
    virtual void dispatchTtsAnnouncement(const QString& text, bool interrupt);

    // announceCoaching() repeats this screen-reader-preference rule (it must skip
    // the m_ttsEnabled gate) — change both together. Does NOT check m_enabled:
    // setEnabledImpl() bypasses it so the confirmation plays while accessibility
    // is being turned off.
    void routeAnnouncement(const QString& text, bool interrupt);

private:
    // The app owns exactly one (main.cpp's, handed to QML through
    // AccessibilityManagerForeign), so a second is a defect — see the constructor.
    static std::atomic<int> s_instanceCount;

    void loadSettings();
    void saveSettings();
    // toggleEnabled() passes announce=false and issues one Assertive announcement
    // itself, avoiding double-speak.
    void setEnabledImpl(bool enabled, bool announce);
    void initTts();
    void initTickSound();
    void initDingSound();

    bool m_enabled = false;
    bool m_ttsEnabled = true;
    bool m_tickEnabled = true;
    int m_tickSoundIndex = 1;  // 1-4
    int m_tickVolume = 100;    // 0-100%
    QPointer<QObject> m_lastAnnouncedItem;
    bool m_shuttingDown = false;

    bool m_extractionAnnouncementsEnabled = true;
    int m_extractionAnnouncementInterval = 5;      // seconds
    QString m_extractionAnnouncementMode = "both"; // "timed", "milestones_only", "both"

    QTextToSpeech* m_tts = nullptr;
    QSoundEffect* m_tickSounds[4] = {nullptr, nullptr, nullptr, nullptr};
    QSoundEffect* m_dingSound = nullptr;
    AppSettings m_settings;

    TranslationManager* m_translationManager = nullptr;
};

#endif // ACCESSIBILITYMANAGER_H
