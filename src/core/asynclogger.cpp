#include "asynclogger.h"

#ifdef Q_OS_ANDROID
#include <android/log.h>
#endif

AsyncLogger* AsyncLogger::s_instance = nullptr;
QtMessageHandler AsyncLogger::s_previousHandler = nullptr;

void AsyncLogger::install()
{
    if (s_instance) return;
    s_instance = new AsyncLogger();
    s_instance->m_running = true;
    s_instance->m_writerThread.start();

    s_previousHandler = qInstallMessageHandler(messageHandler);
}

void AsyncLogger::uninstall()
{
    if (!s_instance) return;

    qInstallMessageHandler(s_previousHandler);
    s_previousHandler = nullptr;

    s_instance->m_running = false;
    s_instance->m_condition.wakeOne();
    s_instance->m_writerThread.wait(2000);

    delete s_instance;
    s_instance = nullptr;
}

void AsyncLogger::messageHandler(QtMsgType type, const QMessageLogContext& context, const QString& msg)
{
    Q_UNUSED(context);

    // Suppress noisy Qt/iOS AVAudioSession warning that fires on every video transition
    // in the screensaver. Harmless: audio session deactivation without prior activation.
    if (type == QtWarningMsg && msg.contains(u"Unbalanced audio session deactivation"))
        return;

    if (!s_instance) {
        if (s_previousHandler) s_previousHandler(type, context, msg);
        return;
    }

    QMutexLocker lock(&s_instance->m_mutex);
    if (s_instance->m_count < BUFFER_SIZE) {
        s_instance->m_buffer[s_instance->m_writePos] = {type, msg};
        s_instance->m_writePos = (s_instance->m_writePos + 1) % BUFFER_SIZE;
        s_instance->m_count++;
        s_instance->m_condition.wakeOne();
    }
    // If buffer full, drop message (prefer responsiveness over completeness).
    // At 5 Hz extraction with verbose logging, 4096 entries ≈ 800 seconds of buffer.
}

void AsyncLogger::WriterThread::run()
{
    while (m_logger->m_running || m_logger->m_count > 0) {
        LogEntry entry;
        {
            QMutexLocker lock(&m_logger->m_mutex);
            while (m_logger->m_count == 0) {
                if (!m_logger->m_running) return;
                m_logger->m_condition.wait(&m_logger->m_mutex, 100);
            }

            // Moved out so the slot's QString memory is freed.
            entry = std::move(m_logger->m_buffer[m_logger->m_readPos]);
            m_logger->m_readPos = (m_logger->m_readPos + 1) % BUFFER_SIZE;
            m_logger->m_count--;
        }

#ifdef Q_OS_ANDROID
        int prio;
        switch (entry.type) {
        case QtDebugMsg:    prio = ANDROID_LOG_DEBUG; break;
        case QtInfoMsg:     prio = ANDROID_LOG_INFO;  break;
        case QtWarningMsg:  prio = ANDROID_LOG_WARN;  break;
        case QtCriticalMsg: prio = ANDROID_LOG_ERROR;  break;
        case QtFatalMsg:    prio = ANDROID_LOG_FATAL;  break;
        default:            prio = ANDROID_LOG_DEBUG;  break;
        }
        __android_log_print(prio, "Decenza", "%s", qPrintable(entry.message)); // log-marker-exempt: terminal console writer must not reenter the Qt handler it drains
#else
        fprintf(stderr, "%s\n", qPrintable(entry.message)); // log-marker-exempt: terminal console writer must not reenter the Qt handler it drains
#endif
    }
}
