#pragma once

// A QNetworkAccessManager whose replies are scripted in order, for controller tests.

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

#include <cstring>
#include <utility>

class ScriptedReply final : public QNetworkReply {
public:
    ScriptedReply(const QNetworkRequest& request, QByteArray body, QNetworkReply::NetworkError error,
                  int delayMs, int httpStatus, QObject* parent)
        : QNetworkReply(parent)
        , m_body(std::move(body))
        , m_error(error)
        , m_httpStatus(httpStatus)
    {
        setRequest(request);
        setUrl(request.url());
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
        if (delayMs >= 0) QTimer::singleShot(delayMs, this, [this] { finish(); });
    }

    void release() { finish(); }

    void abort() override
    {
        if (m_finished || m_aborted)
            return;
        m_aborted = true;
        setError(QNetworkReply::OperationCanceledError, QStringLiteral("Request canceled"));
        // Synchronous, as Qt's own abort() is (qnetworkreplyhttpimpl.cpp:287-292 in 6.12.1).
        finish();
    }

    qint64 bytesAvailable() const override
    {
        return m_body.size() - m_offset + QNetworkReply::bytesAvailable();
    }

protected:
    qint64 readData(char* data, qint64 maxSize) override
    {
        const qint64 count = qMin(maxSize, qint64(m_body.size() - m_offset));
        if (count <= 0)
            return -1;
        memcpy(data, m_body.constData() + m_offset, size_t(count));
        m_offset += count;
        return count;
    }

private:
    void finish()
    {
        if (m_finished)
            return;
        m_finished = true;
        if (m_aborted) {
            emit finished();
            return;
        }
        if (m_error != QNetworkReply::NoError) {
            if (m_httpStatus >= 400) setAttribute(QNetworkRequest::HttpStatusCodeAttribute, m_httpStatus);
            setError(m_error, QStringLiteral("Scripted network failure"));
        } else {
            setAttribute(QNetworkRequest::HttpStatusCodeAttribute, m_httpStatus);
            if (!m_body.isEmpty()) emit readyRead();
        }
        setFinished(true);
        emit finished();
    }

    QByteArray m_body;
    QNetworkReply::NetworkError m_error = QNetworkReply::NoError;
    int m_httpStatus = 200;
    qint64 m_offset = 0;
    bool m_aborted = false;
    bool m_finished = false;
};

class ScriptedNam final : public QNetworkAccessManager {
public:
    struct Response {
        QByteArray body;
        QNetworkReply::NetworkError error = QNetworkReply::NoError;
        int delayMs = 0; // Negative holds the reply for explicit release.
        int httpStatus = 200;  // error replies can supply a 4xx or 5xx status
    };

    QList<QNetworkRequest> requests;
    QList<QByteArray> requestBodies;
    QList<Response> responses;

protected:
    QNetworkReply* createRequest(Operation operation, const QNetworkRequest& request,
                                 QIODevice* outgoingData) override
    {
        Q_UNUSED(operation);
        requests.append(request);
        requestBodies.append(outgoingData ? outgoingData->readAll() : QByteArray());
        if (responses.isEmpty()) {
            qWarning("ScriptedNam: unscripted request to %s", qPrintable(request.url().toString()));
            return new ScriptedReply(request, {}, QNetworkReply::ConnectionRefusedError, 0, 0, this);
        }
        const Response response = responses.takeFirst();
        return new ScriptedReply(request, response.body, response.error, response.delayMs,
                                 response.httpStatus, this);
    }
};
