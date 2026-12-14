#pragma once

#include <QDir>
#include <QString>
#include <QStringList>

// Long-form per-tool documentation, kept OUT of the `tools/list` descriptions,
// whose every byte is paid on every listing by every client. Read on demand via
// `get_agent_file(topic)` or `decenza://tools/<topic>`.
//
// Both surfaces derive their topic list from the resource directory, so adding a
// markdown file to resources/ai/tools/ (and to resources/ai.qrc) is the whole job.
namespace McpAgentDocs {

inline QString topicPath(const QString& topic)
{
    return QStringLiteral(":/ai/tools/%1.md").arg(topic);
}

inline QStringList availableTopics()
{
    QStringList topics;
    const QDir dir(QStringLiteral(":/ai/tools"));
    const QStringList files = dir.entryList(QStringList{QStringLiteral("*.md")}, QDir::Files,
                                            QDir::Name);
    topics.reserve(files.size());
    for (const QString& file : files)
        topics << file.left(file.size() - 3);  // strip ".md"
    return topics;
}

}  // namespace McpAgentDocs
