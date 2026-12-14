#pragma once

#include <QDateTime>
#include <QHash>
#include <QString>

// A per-caller, per-minute event counter, used by RemoteAccess (failed token
// attempts per source address) and the stateless MCP era (control-category tool
// calls per peer).
//
// KEYED, never global: one caller must not be able to exhaust another's
// allowance, and a stateless request has no session to count against.
class McpRateWindow {
public:
    // Records one event against `key` and reports whether that puts it OVER
    // `maxPerMinute`. Counts before deciding, so a failed or refused call still
    // consumes budget — otherwise a caller could spin on failures for free.
    bool recordAndCheckOverLimit(const QString& key, int maxPerMinute)
    {
        const QDateTime now = QDateTime::currentDateTimeUtc();
        pruneStaleWindows(now);

        Window& window = m_windows[key];
        if (!window.start.isValid() || window.start.secsTo(now) >= WindowSeconds) {
            window.start = now;
            window.count = 0;
            window.suppressionLogged = false;
        }
        window.count++;
        return window.count > maxPerMinute;
    }

    // True exactly ONCE per window, for a single "further requests are being
    // dropped" line rather than one per refused request.
    bool takeSuppressionLogSlot(const QString& key)
    {
        auto it = m_windows.find(key);
        if (it == m_windows.end() || it->suppressionLogged)
            return false;
        it->suppressionLogged = true;
        return true;
    }

    // The running total tells a stray probe from a scanner at thousands a minute.
    //
    // Read it straight after recordAndCheckOverLimit(), which rolls the window
    // first; on its own it reports an expired window's old count (no pruning
    // in a const accessor).
    int countInWindow(const QString& key) const
    {
        const auto it = m_windows.constFind(key);
        return it == m_windows.constEnd() ? 0 : it->count;
    }

    // A fresh listener owes nobody a carried-over count.
    void clear() { m_windows.clear(); }

    // Drop windows that can no longer affect any decision, WITHOUT recording an
    // event. Call it from whatever periodic tick the owner already has: after
    // traffic stops nothing calls record, so the last keys would otherwise stay
    // resident for the process lifetime.
    void pruneNow() { pruneStaleWindows(QDateTime::currentDateTimeUtc()); }

private:
#ifdef DECENZA_TESTING
    friend class tst_McpServerProtocol;
#endif
    struct Window {
        int count = 0;
        bool suppressionLogged = false;
        QDateTime start;
    };

    // Keyed on a caller-supplied address, so without this the hash grows by one
    // entry per distinct peer ever seen. An entry two windows old would be reset
    // by a new event anyway, so forgetting it changes no outcome.
    void pruneStaleWindows(const QDateTime& now)
    {
        for (auto it = m_windows.begin(); it != m_windows.end();) {
            if (it->start.isValid() && it->start.secsTo(now) >= WindowSeconds * 2)
                it = m_windows.erase(it);
            else
                ++it;
        }
    }

    static constexpr int WindowSeconds = 60;
    QHash<QString, Window> m_windows;
};
