#include "core/diagnosticlogging.h"
#include "webdebuglogger.h"
#include <limits>

#include "core/logpaths.h"
#include "core/logtags.h"
#include "mcp/mcplogfilter.h"

#include <algorithm>
#include <QDebug>
#include <QQmlEngine>
#include <QStandardPaths>
#include <QDir>
#include <QFileInfo>
#include <QTextStream>
#include <QBuffer>
#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif

namespace {
const QString kSessionMarker = McpLogFilter::sessionStartMarker();
// Written by trimLogFile() at the head of what survives a trim, and read by
// sessionIndex()'s headless-fragment scan, which must not mistake it for content.
const QString kTrimBanner = QStringLiteral("... [log trimmed] ...");

QStringList readMatchingSessionLines(QIODevice& file,
    const std::function<bool(const QString&)>& matches, int maxLines,
    QString* readError, qint64* readOffset)
{
    // Backwards in blocks, newest line first. The current session is the one after
    // the LAST marker, so the first marker met ends the read. With no marker at all
    // (the DECENZA_TESTING constructor, or a log predating markers) the read reaches
    // the start of the file, which reads it as one session rather than as nothing.
    constexpr qint64 kBlock = 64 * 1024;
    const QByteArray marker = kSessionMarker.toUtf8();
    QStringList newestFirst;
    QByteArray carry;  // a line split across the block boundary, completed by the next read
    qint64 pos = file.size();
    bool done = false;
    while (!done && pos > 0) {
        const qint64 from = qMax<qint64>(0, pos - kBlock);
        QByteArray chunk = file.seek(from) ? file.read(pos - from) : QByteArray();
        if (chunk.size() != pos - from) {
            *readError = file.errorString();
            *readOffset = from;
            break;
        }
        chunk += carry;
        carry.clear();
        pos = from;
        qsizetype end = chunk.size();
        while (end >= 0) {
            const qsizetype nl = end > 0 ? chunk.lastIndexOf('\n', end - 1) : -1;
            if (nl < 0 && pos > 0) {
                carry = chunk.left(end);
                break;
            }
            QByteArray raw = chunk.mid(nl + 1, end - nl - 1);
            if (raw.endsWith('\r'))
                raw.chop(1);
            if (raw.startsWith(marker)) {
                done = true;
                break;
            }
            const QString line = QString::fromUtf8(raw);
            if (matches(line)) {
                newestFirst.append(line);
                if (maxLines > 0 && newestFirst.size() >= maxLines) {
                    done = true;
                    break;
                }
            }
            if (nl < 0)
                break;
            end = nl;
        }
    }
    std::reverse(newestFirst.begin(), newestFirst.end());
    return newestFirst;
}

QString portableSource(QString file)
{
    file.replace(QLatin1Char('\\'), QLatin1Char('/'));
    for (const auto* root : {"/qml/", "/src/"}) {
        const auto pos = file.lastIndexOf(QLatin1String(root));
        if (pos >= 0)
            return file.mid(pos + 1);
    }
    if (file.startsWith(QLatin1String("qrc:/")))
        return file.mid(5);
    // Do not persist the builder's home directory for Qt/platform source files.
    return QFileInfo(file).fileName();
}

QString diagnosticContext(const QMessageLogContext& context)
{
    QStringList fields;
    if (context.category && *context.category && QByteArray(context.category) != "default")
        fields.append(QStringLiteral("category=%1").arg(QString::fromUtf8(context.category)));
    if (context.file && *context.file) {
        QString source = portableSource(QString::fromUtf8(context.file));
        if (context.line > 0)
            source += QLatin1Char(':') + QString::number(context.line);
        fields.append(QStringLiteral("source=%1").arg(source));
    }
    if ((!context.file || !*context.file || context.line <= 0)
        && context.function && *context.function)
        fields.append(QStringLiteral("function=%1").arg(QString::fromUtf8(context.function)));
    QString result = fields.join(QLatin1Char(' '));
    result.replace(QLatin1Char('\n'), QLatin1Char(' '));
    result.replace(QLatin1Char('\r'), QLatin1Char(' '));
    return result.isEmpty() ? QString() : QStringLiteral(" {%1}").arg(result);
}

QString qmlMessage(const QString& subsystem, QString emitter, const QString& message)
{
    emitter.replace(QLatin1Char(']'), QLatin1Char('_'));
    emitter.replace(QLatin1Char('\n'), QLatin1Char(' '));
    emitter.replace(QLatin1Char('\r'), QLatin1Char(' '));
    const QString owner = DecenzaLog::isRegistered(subsystem)
        ? subsystem : QString::fromLatin1(DECENZA_LOG_MARKER_RUNTIME);
    return DecenzaLog::prefix(owner, emitter) + QLatin1Char(' ') + message;
}
}

#ifdef Q_OS_ANDROID
// Java may run before Qt loads (receivers/services) or before install(). It
// keeps those records in logcat; once the logger exists, this is the sole write.
extern "C" JNIEXPORT jboolean JNICALL
Java_io_github_kulitorum_decenza_1de1_DiagnosticLog_writeNative(
    JNIEnv*, jclass, jint priority, jstring owner, jstring emitter, jstring message)
{
    if (!WebDebugLogger::instance())
        return JNI_FALSE;
    const QString text = qmlMessage(QJniObject(owner).toString(),
                                    QJniObject(emitter).toString(), QJniObject(message).toString());
    const QMessageLogger logger(nullptr, 0, nullptr, "android");
    if (priority >= 6)
        logger.critical().noquote() << text;
    else if (priority == 5)
        logger.warning().noquote() << text;
    else if (priority == 4)
        logger.info().noquote() << text;
    else
        logger.debug().noquote() << text;
    return JNI_TRUE;
}
#endif

WebDebugLogger* WebDebugLogger::s_instance = nullptr;
QtMessageHandler WebDebugLogger::s_previousHandler = nullptr;

WebDebugLogger* WebDebugLogger::instance()
{
    return s_instance;
}

void WebDebugLogger::install()
{
    if (!s_instance) {
        s_instance = new WebDebugLogger();
        s_previousHandler = qInstallMessageHandler(messageHandler);
    }
}

WebDebugLogger* WebDebugLogger::create(QQmlEngine*, QJSEngine*)
{
    // install() is idempotent and needs nothing from the engine, so calling it
    // here means this never returns null (a null singleton is still truthy in
    // QML: the Kulitorum/Decenza#1661 trap).
    install();
    // A singleton returned from create() is engine-owned by default, and the engine
    // would delete it at teardown while the handler and s_instance still point at it.
    // Logging outlives QML (ShotServer::stop() logs from ~MainController, which
    // aborted under ASan), so the logger is C++-owned and lives to process exit.
    QQmlEngine::setObjectOwnership(s_instance, QQmlEngine::CppOwnership);
    return s_instance;
}

WebDebugLogger::~WebDebugLogger()
{
    // Nothing should destroy the process-wide logger, but never leave s_instance
    // pointing at freed memory. The handler stays installed: it may not be ours to
    // restore (ShotDebugLogger chains over us during a shot), and messageHandler()
    // null-checks s_instance and forwards to the previous handler.
    if (s_instance == this)
        s_instance = nullptr;
}

WebDebugLogger::WebDebugLogger(QObject* parent)
    : QObject(parent)
    , m_startTime(QDateTime::currentDateTime())
{
    m_timer.start();

    // External storage on Android so logs survive APK updates and the user can
    // retrieve them; internal app data everywhere else. Shared with
    // TranslationManager's key dump through logpaths.h.
    m_logFilePath = DecenzaPaths::logsDirectory() + "/debug.log";

    QFile file(m_logFilePath);
    if (file.open(QIODevice::Append | QIODevice::Text)) {
        QTextStream stream(&file);
        stream << "\n" << kSessionMarker << " " << m_startTime.toString(Qt::ISODate) << " ==========\n";
    } else {
        m_writeFailureWarned = true;
        DIAG_WARN(RUNTIME, "WebDebugLogger") << "cannot write session marker to" << m_logFilePath
                   << "-" << file.errorString() << "- this session's log will not persist.";
    }
}

#ifdef DECENZA_TESTING
WebDebugLogger::WebDebugLogger(const QString& testLogFilePath, QObject* parent)
    : QObject(parent)
    , m_startTime(QDateTime::currentDateTime())
{
    m_timer.start();
    m_logFilePath = testLogFilePath;
}

void WebDebugLogger::installForTesting(WebDebugLogger* instance)
{
    s_instance = instance;
}
#endif

void WebDebugLogger::messageHandler(QtMsgType type, const QMessageLogContext& context, const QString& msg)
{
    // Console output; the wall clock comes from qSetMessagePattern.
    if (s_previousHandler) {
        s_previousHandler(type, context, msg);
    }

    if (s_instance) {
        s_instance->handleMessage(type, msg, context);
    }
}

void WebDebugLogger::debug(const QString& subsystem, const QString& emitter, const QString& message)
{
    qDebug().noquote() << qmlMessage(subsystem, emitter, message); // log-marker-exempt: shared QML formatter validates the owner above
}

void WebDebugLogger::info(const QString& subsystem, const QString& emitter, const QString& message)
{
    qInfo().noquote() << qmlMessage(subsystem, emitter, message); // log-marker-exempt: shared QML formatter validates the owner above
}

void WebDebugLogger::warn(const QString& subsystem, const QString& emitter, const QString& message)
{
    qWarning().noquote() << qmlMessage(subsystem, emitter, message); // log-marker-exempt: shared QML formatter validates the owner above
}

void WebDebugLogger::error(const QString& subsystem, const QString& emitter, const QString& message)
{
    qCritical().noquote() << qmlMessage(subsystem, emitter, message); // log-marker-exempt: shared QML formatter validates the owner above
}

void WebDebugLogger::handleMessage(QtMsgType type, const QString& message,
                                   const QMessageLogContext& context)
{
    QString category;
    switch (type) {
    case QtDebugMsg:    category = "DEBUG"; break;
    case QtInfoMsg:     category = "INFO"; break;
    case QtWarningMsg:  category = "WARN"; break;
    case QtCriticalMsg: category = "ERROR"; break;
    case QtFatalMsg:    category = "FATAL"; break;
    }

    double seconds = m_timer.elapsed() / 1000.0;
    const QString envelope = QString("[%1] %2 ")
        .arg(seconds, 8, 'f', 3)
        .arg(category, -5);

    // Parse only the explicit leading identity. No ownership heuristics based on
    // class names, warning text or whichever page happens to be visible.
    QString body = message;
    body.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    body.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    QString identity = DecenzaLog::prefix(QLatin1String(DECENZA_LOG_MARKER_RUNTIME),
                                         QStringLiteral("Unattributed"));
    const auto close = body.indexOf(QLatin1Char(']'));
    if (body.startsWith(QLatin1Char('[')) && close > 1
        && DecenzaLog::isRegistered(body.mid(1, close - 1))) {
        qsizetype end = close + 1;
        while (end < body.size() && body.at(end) == QLatin1Char('[')) {
            const auto tagEnd = body.indexOf(QLatin1Char(']'), end);
            if (tagEnd < 0 || body.mid(end, tagEnd - end).contains(QLatin1Char('\n')))
                break;
            end = tagEnd + 1;
        }
        identity = body.left(end);
        body.remove(0, end);
        if (body.startsWith(QLatin1Char(' ')))
            body.remove(0, 1);
    }
    const QString origin = (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)
        ? diagnosticContext(context) : QString();
    QStringList lines;
    for (const auto& part : body.split(QLatin1Char('\n')))
        lines.append(envelope + identity + QLatin1Char(' ') + part + origin);

    QMutexLocker locker(&m_mutex);
    m_lines.append(lines);

    while (m_lines.size() > m_maxLines) {
        m_lines.removeFirst();
    }

    // Write to file with m_mutex released — holding it across the write would
    // block every other logging thread on disk I/O. writeToFile() takes
    // m_fileMutex, which orders the file operations without ordering the buffer.
    locker.unlock();
    // Reserve and enqueue under the same file lock so concurrent logging
    // threads cannot deliver a newer sequence before an older one.
    QMutexLocker fileDeliveryLocker(m_fileMutex.get());
    const qint64 lastSequence = writeToFile(lines.join(QLatin1Char('\n')));
    const qint64 firstSequence = lastSequence - lines.size() + 1;

    // lineAppended is delivered from the event loop, never from here: this runs
    // inside the global message handler, inside whatever frame logged (Qt's own
    // internals included), and a direct emit ran QML JS in the middle of those
    // frames (suspected in #2030).
    //
    // A delivery whose slot logs posts nothing: the line is still buffered and
    // written, but re-delivering it would make every delivery queue the next.
    // The flag is per-thread because a line logged on another thread meanwhile is
    // a real line and must still be delivered. This only guards slots on this
    // object's thread; a receiver elsewhere gets a second queued hop.
    static thread_local bool delivering = false;
    if (delivering)
        return;
    QMetaObject::invokeMethod(this, [this, type, lines, firstSequence] {
        struct Guard {
            ~Guard() { delivering = false; }
        } guard;
        delivering = true;
        qint64 sequence = firstSequence;
        for (const auto& line : lines)
            emit lineAppended(type, line, sequence++);
    }, Qt::QueuedConnection);
}

qint64 WebDebugLogger::writeToFile(const QString& line)
{
    // Held across the append AND the trim below — see m_fileMutex's declaration.
    QMutexLocker fileLocker(m_fileMutex.get());
    // Each physical line has its own fence, while the entire diagnostic stays
    // one append/trim operation. Views may suppress lines already in a snapshot.
    *m_writtenSequence += line.count(QLatin1Char('\n')) + 1;
    const qint64 sequence = *m_writtenSequence;

    QFile file(m_logFilePath);
    if (file.open(QIODevice::Append | QIODevice::Text)) {
        QTextStream stream(&file);
        stream << line << "\n";
        file.close();

        if (file.size() > MAX_LOG_FILE_SIZE) {
            trimLogFile();
        }
    } else if (!m_writeFailureWarned) {
        // Once only: every subsequent line hits the same open(). This reaches
        // stderr only, since the connections views read this same file.
        m_writeFailureWarned = true;
        DIAG_WARN(RUNTIME, "WebDebugLogger") << "cannot write" << m_logFilePath
                   << "-" << file.errorString()
                   << "- all subsequent log lines will be lost from the persisted "
                      "file, the connections views, Share, and app action=log.";
    }
    return sequence;
}

void WebDebugLogger::trimLogFile()
{
    // Recursive: writeToFile() already holds this when it calls us, and a direct
    // caller does not.
    QMutexLocker fileLocker(m_fileMutex.get());

    QFile file(m_logFilePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        // Latched: writeToFile() re-checks the size after every line, so a trim
        // that cannot read the file is retried forever while the file grows past
        // its 2 MB cap.
        if (!m_trimFailureWarned) {
            m_trimFailureWarned = true;
            DIAG_WARN(RUNTIME, "WebDebugLogger") << "cannot open" << m_logFilePath
                       << "to read for trimming -" << file.errorString()
                       << "- the log will keep growing past its" << MAX_LOG_FILE_SIZE
                       << "byte cap. This warning is not repeated.";
        }
        return;
    }

    QByteArray content = file.readAll();
    file.close();

    // ~80%, to avoid frequent trimming
    qint64 keepSize = MAX_LOG_FILE_SIZE * 80 / 100;
    if (content.size() <= keepSize) {
        return;
    }

    // Keep lines intact.
    qint64 trimPoint = content.size() - keepSize;
    qint64 newlinePos = content.indexOf('\n', trimPoint);
    if (newlinePos == -1) {
        newlinePos = trimPoint;
    }

    // Write the trimmed content behind a banner, and no session marker: the only
    // start time held here is the running session's (m_startTime), while the
    // surviving content belongs to an older one, and sessionIndex() treats every
    // marker as a boundary. A re-emitted marker made a real log enumerate its
    // sessions as 07-29 18:17, 07-28 10:23, 07-29 08:21, 07-29 18:17, 07-30 08:20.
    // If a trim removes the running session's own marker (that session alone
    // exceeds keepSize), sessionIndex() reports the headless fragment with an
    // unknown start: an absent timestamp is recoverable, a wrong one is not.
    //
    // Both writes are checked because the truncate has already happened: a short
    // write (a full disk, a full quota on Android external storage) amputates the
    // log mid-line, and QFile::write is not [[nodiscard]], so -Werror=unused-result
    // cannot catch it.
    if (file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
        const QByteArray banner = (kTrimBanner + "\n").toUtf8();
        const QByteArray tail = content.mid(newlinePos + 1);
        const qint64 wroteBanner = file.write(banner);
        const qint64 wroteTail = file.write(tail);
        if (!file.flush() || wroteBanner != banner.size() || wroteTail != tail.size()) {
            DIAG_WARN(RUNTIME, "WebDebugLogger") << "log trim wrote" << wroteTail << "of"
                       << tail.size() << "bytes to" << m_logFilePath << "-"
                       << file.errorString()
                       << "- the persisted log is now truncated and the lost lines are "
                          "unrecoverable.";
        }
    } else {
        // Latched as above. A transient share violation on Windows or a
        // remounted SD card on Android is enough to start it.
        if (!m_trimFailureWarned) {
            m_trimFailureWarned = true;
            DIAG_WARN(RUNTIME, "WebDebugLogger") << "cannot open" << m_logFilePath
                       << "to trim -" << file.errorString()
                       << "- the log will keep growing past its size cap. This warning "
                          "is not repeated.";
        }
    }
}

QString WebDebugLogger::getPersistedLog() const
{
    QByteArray bytes;
    QString reason;
    return persistedLogReader(std::numeric_limits<qint64>::max() - 1)(&bytes, &reason)
        ? QString::fromUtf8(bytes) : QString();
}

WebDebugLogger::PersistedLogReader WebDebugLogger::persistedLogReader(qint64 maximumBytes) const
{
    return [path = m_logFilePath, mutex = m_fileMutex, maximumBytes](QByteArray* bytes, QString* reason) {
        bytes->clear();
        reason->clear();
        QMutexLocker locker(mutex.get());
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            *reason = QStringLiteral("logReadFailed");
            return false;
        }
        if (maximumBytes <= 0 || file.size() > maximumBytes) {
            *reason = QStringLiteral("fileTooLarge");
            return false;
        }
        *bytes = file.read(qMin(maximumBytes, file.size()) + 1);
        if (file.error() != QFileDevice::NoError || !file.atEnd()) {
            bytes->clear();
            *reason = QStringLiteral("logReadFailed");
            return false;
        }
        return true;
    };
}

QStringList WebDebugLogger::getPersistedLogChunk(qsizetype offset, qsizetype limit, qsizetype* totalLines) const
{
    QMutexLocker locker(m_fileMutex.get());  // a trim rewrites the file
    QFile file(m_logFilePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        locker.unlock();
        // Distinct from a genuinely empty log. QFileInfo's stat-based size()/mtime()
        // (sessionIndex()'s cache key) can succeed even when the file can't be
        // opened, so this warning is the only sign the persisted log is unreadable.
        DIAG_WARN(RUNTIME, "WebDebugLogger") << "failed to open persisted log for reading:" << m_logFilePath
                   << file.errorString();
        if (totalLines) *totalLines = 0;
        return {};
    }

    QTextStream stream(&file);
    QStringList result;
    qsizetype lineNum = 0;

    while (!stream.atEnd()) {
        QString line = stream.readLine();
        if (lineNum >= offset && result.size() < limit) {
            result.append(line);
        }
        lineNum++;
        // Stop once the page is full, unless the caller asked for the total,
        // which counts the whole file.
        if (!totalLines && result.size() >= limit)
            break;
    }

    if (totalLines) *totalLines = lineNum;
    return result;
}

QList<WebDebugLogger::SessionBoundary> WebDebugLogger::sessionIndex(qsizetype* totalLines) const
{
    QMutexLocker locker(&m_sessionIndexMutex);

    const QFileInfo info(m_logFilePath);
    const qint64 size = info.size();
    const QDateTime mtime = info.lastModified();

    if (m_cachedFileSize != size || m_cachedFileMTime != mtime) {
#ifdef DECENZA_TESTING
        ++s_testSessionIndexRebuildCount;
#endif
        qsizetype scannedTotal = 0;
        // Same 100,000-line cap the tool's filtered/tailed reads use — a
        // generous superset of what MAX_LOG_FILE_SIZE (2MB) can ever hold.
        const QStringList allLines = getPersistedLogChunk(0, 100000, &scannedTotal);

        QList<SessionBoundary> sessions;

        // A trim cuts from the front, so it can leave lines whose SESSION START
        // marker is gone. Report them as a boundary at line 0 with an empty
        // timestamp, so the fragment is addressable through session=N and its
        // start is absent rather than borrowed. Only ever the first boundary:
        // later sessions carry their own marker.
        //
        // Two lines can precede the first marker without any orphaned content,
        // and counting either invents a session: the blank line of a fresh log
        // (the constructor writes the marker after a newline), and the trim
        // banner. The banner case shipped: on a real 21,553-line log the trim
        // landed just before a marker, and the banner read as a one-line session.
        qsizetype firstMarkerLine = -1;
        for (qsizetype i = 0; i < allLines.size(); ++i) {
            if (allLines[i].startsWith(kSessionMarker)) {
                firstMarkerLine = i;
                break;
            }
        }
        const qsizetype fragmentEnd =
            (firstMarkerLine >= 0) ? firstMarkerLine : allLines.size();
        bool hasHeadlessFragment = false;
        for (qsizetype i = 0; i < fragmentEnd; ++i) {
            const QString trimmed = allLines[i].trimmed();
            if (!trimmed.isEmpty() && trimmed != kTrimBanner) {
                hasHeadlessFragment = true;
                break;
            }
        }
        if (hasHeadlessFragment)
            sessions.append({0, QString(), 0});

        for (qsizetype i = 0; i < allLines.size(); ++i) {
            if (allLines[i].startsWith(kSessionMarker)) {
                QString ts;
                const qsizetype tsStart = allLines[i].indexOf(kSessionMarker) + kSessionMarker.size();
                const qsizetype tsEnd = allLines[i].indexOf(QStringLiteral("=========="), tsStart);
                if (tsEnd > tsStart)
                    ts = allLines[i].mid(tsStart, tsEnd - tsStart).trimmed();
                sessions.append({i, ts, 0});
            }
        }
        for (qsizetype i = 0; i < sessions.size(); ++i) {
            const qsizetype nextStart = (i + 1 < sessions.size()) ? sessions[i + 1].startLine : scannedTotal;
            sessions[i].lineCount = nextStart - sessions[i].startLine;
        }

        m_cachedSessionIndex = sessions;
        m_cachedTotalLines = scannedTotal;
        m_cachedFileSize = size;
        m_cachedFileMTime = mtime;
    }

    if (totalLines) *totalLines = m_cachedTotalLines;
    return m_cachedSessionIndex;
}

QString WebDebugLogger::logFilePath() const
{
    return m_logFilePath;
}

WebDebugLogger::SessionSnapshotReader WebDebugLogger::sessionSnapshotReader(
    const QStringList& markers, const QString& minLevel, int maxLines, qint64 maximumBytes) const
{
    return [path = m_logFilePath, mutex = m_fileMutex, sequence = m_writtenSequence,
            markers, minLevel, maxLines, maximumBytes] {
        SessionSnapshot snapshot;
        QByteArray contents;
        {
            QMutexLocker locker(mutex.get());
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly)) {
                snapshot.reason = QStringLiteral("logReadFailed");
                return snapshot;
            }
            if (maximumBytes <= 0 || file.size() > maximumBytes) {
                snapshot.reason = QStringLiteral("fileTooLarge");
                return snapshot;
            }
            contents = file.read(qMin(maximumBytes, file.size()) + 1);
            if (file.error() != QFileDevice::NoError || !file.atEnd()) {
                snapshot.reason = QStringLiteral("logReadFailed");
                return snapshot;
            }
            snapshot.sequence = *sequence;
        }
        QBuffer buffer(&contents);
        if (!buffer.open(QIODevice::ReadOnly)) {
            snapshot.reason = QStringLiteral("logReadFailed");
            return snapshot;
        }
        qint64 readOffset = 0;
        snapshot.lines = readMatchingSessionLines(buffer,
            [&markers, &minLevel](const QString& line) {
                return McpLogFilter::lineMatches(line, markers, minLevel);
            }, maxLines, &snapshot.reason, &readOffset);
        if (!snapshot.reason.isEmpty()) snapshot.reason = QStringLiteral("logReadFailed");
        return snapshot;
    };
}

qint64 WebDebugLogger::writtenSequence() const
{
    QMutexLocker fileLocker(m_fileMutex.get());
    return *m_writtenSequence;
}

void WebDebugLogger::clear(bool clearFile)
{
    QMutexLocker locker(&m_mutex);
    m_lines.clear();

    if (clearFile && !m_logFilePath.isEmpty()) {
        locker.unlock();
        // Truncates the same file writeToFile() appends to, so it takes the same
        // lock — otherwise a concurrent append lands in a file being emptied.
        QMutexLocker fileLocker(m_fileMutex.get());
        QFile file(m_logFilePath);
        if (file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
            QTextStream stream(&file);
            stream << "========== LOG CLEARED: " << QDateTime::currentDateTime().toString(Qt::ISODate) << " ==========\n";
            // A session marker is legitimate here, unlike in trimLogFile(): after a
            // clear every following line belongs to the running session, so
            // m_startTime is its true start. Without it the clear banner reads as
            // a headless fragment and the session gets an unknown start.
            stream << "\n" << kSessionMarker << " " << m_startTime.toString(Qt::ISODate)
                   << " ==========\n";
        } else {
            // Never silent: the in-memory buffer is now empty, so the user has
            // been shown a cleared log while the file still holds every line.
            DIAG_WARN(RUNTIME, "WebDebugLogger") << "could not clear" << m_logFilePath << "-"
                       << file.errorString()
                       << "- the in-memory buffer was cleared but the file still holds "
                          "the old log.";
        }
    }
}

int WebDebugLogger::lineCount() const
{
    QMutexLocker locker(&m_mutex);
    return static_cast<int>(m_lines.size());
}
