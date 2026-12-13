#pragma once

#include "core/logtags.h"

#include <QDebug>
#include <QString>

// Logging helpers for [MCP]: sessions, the HTTP/SSE transport and tool dispatch.
// Tiers are in core/logtags.h. The remote-access listener and Tailscale tunnel log
// under [Network] instead (tags RemoteAccess and Tunnel): they serve Remote Web
// Access too.
//
//     [MCP][Server] session 1868a90c initialized, protocol 2025-11-25
//
// Refusals (rate limit, access level, a denied or superseded confirmation, a
// response dropped with its socket) are WARN: the assistant is told and the user
// usually is not, so this line is the only thing explaining why nothing happened.
// These _TAGGED names write stderr only: no class in src/mcp has a logMessage signal.

#define MCP_LOG_TAGGED(tag, msg)  DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_MCP, tag, msg, qDebug)
#define MCP_INFO_TAGGED(tag, msg) DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_MCP, tag, msg, qInfo)
#define MCP_WARN_TAGGED(tag, msg) DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_MCP, tag, msg, qWarning)
