#pragma once

#include "../scaledevice.h"
#include "scalelogging.h"

#include <QTimer>

#include <functional>

// Reports a scale connected only once its first weight frame arrives, so a scale
// stuck at 0 g cannot pass the no-scale shot-abort check.
class WeightFeedWatchdog {
public:
    WeightFeedWatchdog(const ScaleDevice& scale, QString tag, int maxRetries,
                       std::function<void()> reenable, std::function<void(bool)> setConnected)
        : m_scale(scale), m_tag(std::move(tag)), m_maxRetries(maxRetries),
          m_reenable(std::move(reenable)), m_setConnected(std::move(setConnected))
    {
        m_retryTimer.setSingleShot(true);
        m_stallTimer.setSingleShot(true);
        QObject::connect(&m_retryTimer, &QTimer::timeout, &m_retryTimer, [this] { onRetry(); });
        QObject::connect(&m_stallTimer, &QTimer::timeout, &m_stallTimer, [this] { onStall(); });
    }

    // Call when the enable is submitted; the watchdog starts once it reaches the radio
    // (enableIssued()). The shared GATT queue can hold an enable past the 1 s retry, which
    // would then send a second CCCD write. An enable that never goes out leaves the scale
    // unconnected, which BLEManager's connection timeout tears down.
    void armOnIssue() { m_armPending = true; }
    void enableIssued() {
        if (!m_armPending) return;
        m_armPending = false;
        start();
    }
    void start() {
        m_retries = 0;
        m_framesSeen = false;
        m_retryTimer.start(kRetryMs);
        SCALE_LOG_STDERR_DYN(m_tag, QStringLiteral("Waiting for the first weight frame (%1 ms)").arg(kRetryMs));
    }

    // Call on every weight frame.
    void feed() {
        if (!m_framesSeen) {
            m_framesSeen = true;
            m_retryTimer.stop();
            if (m_scale.isConnected()) {
                SCALE_INFO_STDERR_DYN(m_tag, QStringLiteral("Weight frames resumed"));
            } else {
                m_setConnected(true);
                SCALE_INFO_STDERR_DYN(m_tag, DECENZA_BLE_MSG_CONNECTED("first weight frame"));
            }
        }
        m_stallTimer.start(kStallMs);
    }

    void stop() {
        m_armPending = false;
        m_retryTimer.stop();
        m_stallTimer.stop();
        m_framesSeen = false;
        m_retries = 0;
    }

private:
    bool m_armPending = false;
    static constexpr int kRetryMs = 1000;
    static constexpr int kStallMs = 2000;

    void onRetry() {
        if (++m_retries >= m_maxRetries) {
            SCALE_WARN_STDERR_DYN(m_tag, QStringLiteral("No weight frames after %1 retries, reporting disconnected")
                                             .arg(m_maxRetries));
            m_setConnected(false);
            return;
        }
        SCALE_WARN_STDERR_DYN(m_tag, QStringLiteral("No weight frames, re-enabling notifications (retry %1 of %2)")
                                         .arg(m_retries).arg(m_maxRetries));
        m_reenable();
        m_retryTimer.start(kRetryMs);
    }

    void onStall() {
        SCALE_WARN_STDERR_DYN(m_tag, QStringLiteral("No weight frames for %1 ms, re-enabling notifications")
                                         .arg(kStallMs));
        m_framesSeen = false;
        m_retries = 0;
        m_reenable();
        m_retryTimer.start(kRetryMs);
    }

    const ScaleDevice& m_scale;
    const QString m_tag;
    const int m_maxRetries;
    const std::function<void()> m_reenable;
    const std::function<void(bool)> m_setConnected;
    QTimer m_retryTimer;
    QTimer m_stallTimer;
    int m_retries = 0;
    bool m_framesSeen = false;
};
