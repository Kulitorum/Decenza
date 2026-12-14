#pragma once

#include <QObject>
#include <QPointer>
#include <QTcpSocket>
#include <QJsonObject>
#include <QDateTime>
#include <QUuid>
#include <QSet>

class McpSession : public QObject {
    Q_OBJECT
public:
    explicit McpSession(QObject* parent = nullptr)
        : QObject(parent)
        , m_id(QUuid::createUuid().toString(QUuid::WithoutBraces))
        , m_created(QDateTime::currentDateTimeUtc())
        , m_lastActivity(QDateTime::currentDateTimeUtc())
    {}

    QString id() const { return m_id; }
    QDateTime created() const { return m_created; }
    QDateTime lastActivity() const { return m_lastActivity; }
    void touch() { m_lastActivity = QDateTime::currentDateTimeUtc(); }

    bool initialized() const { return m_initialized; }
    void setInitialized(bool v) { m_initialized = v; }

    // The default applies ONLY to a session that never observed an `initialize`
    // (an auto-recovered one); an initialized session answers under whatever it
    // negotiated, header or no header.
    //
    // The spec says to assume `2025-03-26` there, but that revision is no longer
    // NEGOTIABLE, so the lowest supported revision is used instead. Safe: it
    // emits strictly fewer optional fields than any above it.
    //
    // Negotiation does the opposite: an unsupported `initialize` gets the NEWEST
    // revision, as the spec says it SHOULD (see handleInitialize()).
    // `2025-03-26` is still accepted as a HEADER value (see
    // resolveSessionForMessage()).
    QString protocolVersion() const { return m_protocolVersion; }
    void setProtocolVersion(const QString& v) { m_protocolVersion = v; }

    QJsonObject clientCapabilities() const { return m_clientCapabilities; }
    void setClientCapabilities(const QJsonObject& caps) { m_clientCapabilities = caps; }

    QTcpSocket* sseSocket() const { return m_sseSocket.data(); }
    void setSseSocket(QTcpSocket* socket) {
        m_sseSocket = socket;
        if (socket)
            m_hadSseSocket = true;
    }
    bool hadSseSocket() const { return m_hadSseSocket; }

    // "Stateful" only while it holds a *live* SSE stream (server→client push),
    // deliberately NOT the sticky hadSseSocket(). A session mid machine-start
    // confirmation has retained state yet reports false; the reaper guards it
    // separately. Observed 2026-07-12: claude.ai is pure POST and ChatGPT opens
    // SSE only momentarily per exchange; only a LAN `mcp-remote` / Claude Desktop
    // client keeps SSE open. Only stateful sessions count toward MaxSessions, so
    // per-request re-initializing clients cannot exhaust the pool. See
    // docs/CLAUDE_MD/MCP_SERVER.md.
    bool isStateful() const { return !m_sseSocket.isNull(); }

    // Resource subscriptions
    QSet<QString> subscribedResources() const { return m_subscribedResources; }
    void subscribe(const QString& uri) { m_subscribedResources.insert(uri); }
    void unsubscribe(const QString& uri) { m_subscribedResources.remove(uri); }

    // control+settings calls in the current rate window
    int controlCallCount() const { return m_controlCallCount; }
    void incrementControlCalls() { m_controlCallCount++; }
    void resetControlCalls() { m_controlCallCount = 0; }

    // True when the session arrived through the remote connector listener
    // (RemoteAccess) rather than the LAN /mcp route. Informational only (status
    // UI, logs): gating is identical for both. Sticky once set.
    bool isRemote() const { return m_remote; }
    void setRemote(bool remote) { if (remote) m_remote = true; }

private:
    QString m_id;
    QDateTime m_created;
    QDateTime m_lastActivity;
    bool m_initialized = false;
    QJsonObject m_clientCapabilities;
    QPointer<QTcpSocket> m_sseSocket;
    bool m_hadSseSocket = false;
    QSet<QString> m_subscribedResources;
    int m_controlCallCount = 0;
    bool m_remote = false;
    QString m_protocolVersion = QStringLiteral("2025-06-18");
};
