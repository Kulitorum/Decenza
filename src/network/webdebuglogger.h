#pragma once

#include <type_traits>
#include <functional>
#include <memory>
#include <QObject>
#include <QMutex>
#include <QStringList>
#include <QVariantMap>
#include <QElapsedTimer>
#include <QDateTime>
#include <QFile>
#include <QtQmlIntegration/qqmlintegration.h>

class QQmlEngine;
class QJSEngine;

/**
 * Captures Qt debug output for streaming to web interface.
 * Maintains a ring buffer of recent log messages in memory,
 * and persists to a file for crash recovery.
 */
class WebDebugLogger : public QObject {
    Q_OBJECT
    // Exposed by macro, never setContextProperty or a runtime qmlRegisterType,
    // which qmllint cannot see (the Kulitorum/Decenza#1661 defect class; see
    // docs/CLAUDE_MD/QML_GOTCHAS.md).
    QML_ELEMENT
    QML_SINGLETON

public:
    static WebDebugLogger* instance();
    static void install();

    // QML singleton provider. Returns the process-wide instance, installing it if
    // needed: this object owns the global Qt message handler, and a second would
    // fight over it or capture nothing. Never null, which matters because a
    // registered singleton with no instance is truthy in QML
    // (qtdeclarative/src/qml/jsruntime/qv4qmlcontext.cpp:229).
    static WebDebugLogger* create(QQmlEngine* = nullptr, QJSEngine* = nullptr);

    // Bare registered subsystem identifier and emitter name, never inline markers.
    // QML calls are checked against core/logtags.h by check_log_markers.py.
    Q_INVOKABLE void debug(const QString& subsystem, const QString& emitter, const QString& message);
    Q_INVOKABLE void info(const QString& subsystem, const QString& emitter, const QString& message);
    Q_INVOKABLE void warn(const QString& subsystem, const QString& emitter, const QString& message);
    Q_INVOKABLE void error(const QString& subsystem, const QString& emitter, const QString& message);

    // Public so a test can own one built with the testing constructor below.
    // Clears s_instance so the installed message handler cannot dereference a
    // destroyed logger.
    ~WebDebugLogger() override;

    QString getPersistedLog() const;

    // Safe to run after the logger is destroyed: captures only the private path
    // and the shared lock ordering append/trim/clear with the export snapshot.
    using PersistedLogReader = std::function<bool(QByteArray*, QString*)>;
    PersistedLogReader persistedLogReader(qint64 maximumBytes) const;

    struct SessionSnapshot {
        QStringList lines;
        qint64 sequence = 0;
        QString reason;
    };
    // Retains file identity/locking/fence without retaining or dereferencing this
    // QObject. Copies bytes and fence together, then filters outside the lock.
    // Reads only the latest persisted session; maxLines > 0 keeps its newest matches.
    using SessionSnapshotReader = std::function<SessionSnapshot()>;
    SessionSnapshotReader sessionSnapshotReader(const QStringList& markers,
        const QString& minLevel, int maxLines, qint64 maximumBytes) const;

    QStringList getPersistedLogChunk(qsizetype offset, qsizetype limit, qsizetype* totalLines = nullptr) const;

    // One "========== SESSION START: ... ==========" marker in the persisted log.
    struct SessionBoundary {
        qsizetype startLine;
        QString timestamp;
        qsizetype lineCount;
    };

    // Session-boundary index for the persisted log (app action=log's sessions/session
    // modes), cached on the file's size + mtime and rebuilt only when either
    // changes.
    QList<SessionBoundary> sessionIndex(qsizetype* totalLines = nullptr) const;

    void clear(bool clearFile = false);

    int lineCount() const;

    QString logFilePath() const;

    // Sequence of the last physical line written to the file. A view's Clear moves its
    // boundary here, so deliveries still queued for older lines do not refill it.
    Q_INVOKABLE qint64 writtenSequence() const;

signals:
    // One emission per captured line, after it is in the buffer and on disk.
    // `sequence` numbers each physical line (see writtenSequence()).
    //
    // QtMsgType reaches QML and QSignalSpy without a Q_DECLARE_METATYPE (it has
    // none: qtbase/src/corelib/global/qlogging.h:30). moc's SignalData::metaTypes()
    // emits QMetaType::fromType<> for every argument
    // (qtbase/src/corelib/kernel/qtmochelpers.h:381-395). The 0x80000000 flag on its
    // string-table entry is IsUnresolvedType (qtmocconstants.h:89), which concerns
    // introspection by name, not marshalling. QML handlers can ignore the
    // parameter: lineMatches() reads the level tag from the line text.
    //
    // Always delivered queued, on this object's thread — never from inside the
    // message handler (see handleMessage()). A line a slot on this thread logs is
    // recorded but not re-delivered; a receiver on another thread gets no such guard.
    void lineAppended(QtMsgType type, const QString& line, qint64 sequence);

public:

#ifdef DECENZA_TESTING
    // Test-only: construct pointed at an explicit file instead of the real log
    // path, so a test can seed exact content/size/mtime without touching
    // s_instance or the real debug.log. Writes no session-start marker.
    explicit WebDebugLogger(const QString& testLogFilePath, QObject* parent = nullptr);

    // Test-only: point instance() at a test-owned object, so a real
    // registerDebugTools() handler under test reads test-controlled content.
    // Does not take ownership; pass nullptr to restore no singleton.
    static void installForTesting(WebDebugLogger* instance);

    static int testSessionIndexRebuildCount() { return s_testSessionIndexRebuildCount; }
    static void resetTestSessionIndexRebuildCount() { s_testSessionIndexRebuildCount = 0; }

    // Reaches handleMessage(), so a test can drive capture directly instead of
    // installing the global handler — which would capture the whole process's
    // logging, QtTest's own included, and make the assertions depend on it.
    friend class tst_WebDebugLogger;
#endif

private:
    explicit WebDebugLogger(QObject* parent = nullptr);

    void handleMessage(QtMsgType type, const QString& message,
                       const QMessageLogContext& context = QMessageLogContext());
    // Returns the sequence assigned to `line`, which may hold several lines.
    qint64 writeToFile(const QString& line);
    void trimLogFile();

    static void messageHandler(QtMsgType type, const QMessageLogContext& context, const QString& msg);
    static QtMessageHandler s_previousHandler;
    static WebDebugLogger* s_instance;

    mutable QMutex m_mutex;

    // Serialises everything that touches the FILE: the append in writeToFile(),
    // the truncate-and-rewrite in trimLogFile(), and the truncate in clear().
    //
    // Not m_mutex, which guards the in-memory ring buffer and is released before
    // writeToFile() so logging threads do not block on disk I/O. handleMessage()
    // runs on the database and network threads as well as the main one, so
    // without this two trims can each truncate and write their own tail, losing
    // the first one's lines, and an append can land in a file being rewritten.
    //
    // Recursive because writeToFile() calls trimLogFile() while holding it, and
    // trimLogFile() is also called directly (tests) where it must lock for itself.
    std::shared_ptr<QRecursiveMutex> m_fileMutex = std::make_shared<QRecursiveMutex>();
    std::shared_ptr<qint64> m_writtenSequence = std::make_shared<qint64>(0); // guarded by m_fileMutex
    QStringList m_lines;
    int m_maxLines = 500;   // Ring buffer size
    QElapsedTimer m_timer;
    QDateTime m_startTime;

    // File persistence
    QString m_logFilePath;
    static constexpr qint64 MAX_LOG_FILE_SIZE = 2 * 1024 * 1024;  // several days of sessions
    // Set the first time writeToFile() fails to open the file, so the failure is
    // reported once rather than per line. Both connections views and
    // app action=log/Share read only the persisted file, so an unwritable log
    // leaves them all empty.
    bool m_writeFailureWarned = false;
    // Same latch for the trim path, separate because it is a different diagnosis:
    // a file that cannot be opened to trim keeps every line and grows past the
    // 2 MB cap without bound, since writeToFile() retries the trim after every
    // line. The symptom is a huge debug.log whose recent past is unreachable.
    bool m_trimFailureWarned = false;

    // Session-index cache (see sessionIndex()). Separate mutex from m_mutex,
    // which guards the in-memory ring buffer, not the persisted file.
    mutable QMutex m_sessionIndexMutex;
    mutable QList<SessionBoundary> m_cachedSessionIndex;
    mutable qsizetype m_cachedTotalLines = 0;
    mutable qint64 m_cachedFileSize = -1;
    mutable QDateTime m_cachedFileMTime;

#ifdef DECENZA_TESTING
    static inline int s_testSessionIndexRebuildCount = 0;
#endif
};

// Qt tests is_default_constructible BEFORE HasSingletonFactory when it picks a QML_SINGLETON's
// construction mode (qtdeclarative/src/qml/qml/qqmlprivate.h:195-198), so a default-constructible
// singleton gets `new T` (:190) and create() is never called, with no diagnostic from the
// compiler, moc, qmllint or the suite. AccessibilityManager shipped that; see
// docs/CLAUDE_MD/QML_GOTCHAS.md. WebDebugLogger is safe only because its zero-argument
// constructor is private, so assert it.
static_assert(!std::is_default_constructible_v<WebDebugLogger>,
              "WebDebugLogger is a QML_SINGLETON with a create() factory: it must NOT be "
              "default-constructible, or Qt will 'new' its own instance and never call create().");
