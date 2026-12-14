#pragma once

#include <QHash>
#include <QList>
#include <QPair>
#include <QString>

#include <limits>

// Collapses a repeating log line, carrying the count of what it stood in for.
//
// One class for the periodic sources — the MMR USB-charger keepalive (60 s), the memory sampler
// (60 s) and the ShotServer request log (a 5 s browser poll). In a 48-hour tablet capture they were
// 3,147 + 3,107 + 954 lines, 35% of the entire log, each near-identical to the one before it.
//
// NOT a general log filter and NOT tied to a category: callers keep their own
// qDebug()/qWarning() and their own wording. All this decides is whether to speak.
//
// NO TIMERS
// ---------
// The window is checked against the message's own arrival, not driven by a QTimer — a suppressed
// run is flushed by the next message in that run. That keeps this a pure decision function with no
// ownership, no thread affinity and nothing to stop; a source that falls silent mid-window has its
// last suppressed count folded into the next line it does emit.
class LogCollapse
{
public:
    // ON RUN ENDS, which is the one thing a caller has to get right.
    //
    // A source that runs for the process lifetime cannot leak — the memory sampler, the battery
    // poll. Every OTHER source eventually goes quiet, and when it does its pending tally sits in
    // the table until the next run reuses the key and prints it annotated with a span measured to
    // THAT moment: last week's repeat count on today's first line. Such a source must flush() or
    // flushAll() at whatever event ends its run. Every declaration site states which kind it is
    // and where it flushes.
    //
    // Not a constructor mode with a destructor assert: process exit is not a run end anyone can
    // observe, so an episodic source legitimately holds a tally when destroyed — MqttClient, which
    // flushes on every reconnect, would abort at teardown.

    // A window meaning "an unchanged line is never worth repeating, at any spacing".
    //
    // The DEFAULT for a periodic source, and every periodic caller uses it. The question is "does a
    // repeat carry anything", not "how often may it repeat": a byte-identical charger keepalive an
    // hour after the last one tells a reader exactly what the last one did, and costs a line of a
    // ring buffer that has to hold everything else.
    //
    // A CHANGED line emits at once, and the run-end flush prints the tally. The cost is that
    // silence no longer distinguishes "healthy" from "stopped" until the flush — accepted, because
    // for every caller a death is visible in lines this one does not own (a disconnect, a broker
    // error, a server stop).
    //
    // A source that is already gated on a PROBLEM does not want this and must keep a real window:
    // its repeats are evidence, not reassurance. BleGattQueue's dispatch line is the one such
    // caller — it speaks only above a foreign-wait threshold, within episodes lasting under a
    // second, so a window is what separates two operations inside one stall.
    static constexpr qint64 kChangesOnly = std::numeric_limits<qint64>::max();

    // A CHANGED text always emits immediately regardless of the window: a value that moved is the
    // interesting event.
    explicit LogCollapse(qint64 windowMs) : m_windowMs(windowMs) {}

    // What a single emitted line stood in for.
    struct Collapsed
    {
        int suppressed = 0;   // identical lines swallowed since the last emit
        qint64 spanMs = 0;    // wall time those lines actually covered
        // The emit was a CHANGED text, so the count is the PREVIOUS text's run, not this
        // line's. Without it "Sun times request failed (+11 identical…)" read as eleven
        // failures when it stood for eleven suppressed successes.
        bool ofPreviousText = false;
        QString previousText = {};
    };

    // `out` is 0/0 on the first line; on a CHANGED text, the previous text's tally.
    // `nowMs` is passed in rather than read from a clock so the caller can reuse a timestamp it
    // already has, and so this is testable without waiting.
    bool shouldLog(const QString& key, const QString& text, qint64 nowMs, Collapsed* out)
    {
        Entry& e = m_entries[key];
        const bool changed = (e.text != text);
        // An explicit branch rather than leaning on kChangesOnly being unreachably large: a
        // sentinel that works by arithmetic accident is one refactor away from a wrapping subtraction.
        const bool windowElapsed =
            (m_windowMs != kChangesOnly) && (nowMs - e.lastEmitMs) >= m_windowMs;

        if (!e.everEmitted || changed || windowElapsed) {
            if (out) {
                *out = pending(e, nowMs);
                out->ofPreviousText = e.everEmitted && changed;
                if (out->ofPreviousText)
                    out->previousText = e.text;
            }
            e.text = text;
            e.lastEmitMs = nowMs;
            e.suppressed = 0;
            e.everEmitted = true;
            return true;
        }

        e.suppressed++;
        if (out)
            *out = {};
        return false;
    }

    // How many keys are live, and whether one of them is `key`. For a caller that must BOUND its
    // key space: the collapse limits repeats within a key and says nothing about how many keys
    // exist, so a caller keying on attacker- or noise-supplied data (a frame's command byte, say)
    // has to fold past a cap of its own. See scaleFrameShapeLine().
    qsizetype keyCount() const { return m_entries.size(); }
    bool hasKey(const QString& key) const { return m_entries.contains(key); }

    // For an EPISODIC source, called by the code that observes the run end (a broker recovering).
    // See ON RUN ENDS above.
    Collapsed flush(const QString& key, qint64 nowMs)
    {
        const auto it = m_entries.constFind(key);
        if (it == m_entries.cend())
            return {};
        const Collapsed c = pending(*it, nowMs);
        m_entries.erase(it);
        return c;
    }

    // For an episodic source keyed by something it does not enumerate: the GATT queue keys its
    // dispatch line by operation LABEL. The caller must LOG what comes back; dropping it discards
    // the tallies.
    QList<QPair<QString, Collapsed>> flushAll(qint64 nowMs)
    {
        QList<QPair<QString, Collapsed>> out;
        for (auto it = m_entries.cbegin(); it != m_entries.cend(); ++it) {
            if (it->suppressed > 0)
                out.append({it.key(), pending(*it, nowMs)});
        }
        m_entries.clear();
        return out;
    }

    // Centralized so callers cannot word the same annotation differently (the hand-written
    // [USB Scale] prefix drifted at 21 of 73 sites).
    //
    // M IS THE MEASURED SPAN, NOT THE WINDOW. The window is only a MINIMUM: a run that repeated for
    // two minutes and then went quiet for three hours gets flushed by the next line three hours
    // later, and "in the last 600 s" would date a stale burst to the moment a reader is looking at.
    // For periodic callers the two numbers are near-identical, so the error would survive review.
    static QString suffix(const Collapsed& c)
    {
        if (c.suppressed <= 0)
            return QString();
        if (c.ofPreviousText)
            return QStringLiteral(" (priorMessage=\"%1\" repeated %2 over %3 s)")
                .arg(quotedPreviousText(c), repeatedCount(c.suppressed), QString::number(c.spanMs / 1000));
        return QStringLiteral(" (+%1 identical in the preceding %2 s)")
            .arg(c.suppressed)
            .arg(c.spanMs / 1000);
    }

    // For a caller whose key is a BUCKET rather than the whole line: the suppressed
    // lines were alike, not identical, and saying "identical" would tell a reader the
    // numbers never moved when they moved within the bucket.
    static QString suffixSimilar(const Collapsed& c)
    {
        if (c.suppressed <= 0)
            return QString();
        if (c.ofPreviousText)
            return QStringLiteral(" (priorMessage=\"%1\" repeated %2, values varying, over %3 s)")
                .arg(quotedPreviousText(c), repeatedCount(c.suppressed), QString::number(c.spanMs / 1000));
        return QStringLiteral(" (+%1 similar in the preceding %2 s)")
            .arg(c.suppressed)
            .arg(c.spanMs / 1000);
    }

private:
    static QString quotedPreviousText(const Collapsed& c)
    {
        // Collapse keys may describe a bucket; bound and quote that identity as data.
        QString text = c.previousText.left(192).simplified();
        text.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
        text.replace(QLatin1Char('"'), QStringLiteral("\\\""));
        return text;
    }

    static QString repeatedCount(int n)
    {
        return n == 1 ? QStringLiteral("once more") : QStringLiteral("%1 more times").arg(n);
    }

    struct Entry
    {
        QString text;
        qint64 lastEmitMs = 0;
        int suppressed = 0;
        bool everEmitted = false;
    };

    static Collapsed pending(const Entry& e, qint64 nowMs)
    {
        return {e.suppressed, e.everEmitted ? nowMs - e.lastEmitMs : 0};
    }

    qint64 m_windowMs;
    QHash<QString, Entry> m_entries;
};
