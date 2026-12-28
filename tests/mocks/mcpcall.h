#pragma once

#include "mcp/mcptoolregistry.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <memory>

// Calls a tool as an AI client with full access does, and waits for its reply.
inline QJsonObject callMcpTool(const McpToolRegistry& registry, const QString& name, const QJsonObject& args)
{
    // Shared: a reply that comes after the wait gives up must not write into this frame.
    struct State { QJsonObject reply; bool responded = false; };
    const auto state = std::make_shared<State>();
    QString error;
    registry.callAsyncTool(name, args, 2, error, [state](const QJsonObject& reply) {
        state->reply = reply;
        state->responded = true;
    });
    QElapsedTimer timer;
    timer.start();
    while (error.isEmpty() && !state->responded && timer.elapsed() < 5000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    if (!state->responded)
        qWarning() << name << "did not reply:" << error;
    return state->reply;
}
