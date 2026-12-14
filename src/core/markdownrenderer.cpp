#include "core/diagnosticlogging.h"
#include "markdownrenderer.h"

#include <QDebug>
#include <QTextDocument>

QString MarkdownRenderer::toHtml(const QString& markdown) const
{
    if (markdown.isEmpty())
        return QString();

    QTextDocument doc;
    // MarkdownNoHTML is REQUIRED. MarkdownDialectGitHub does NOT include it, so raw HTML
    // in the source is re-emitted as live markup — verified on Qt 6.11.1, an untrusted
    // `<a href="https://attacker/x">` survives as a real link — and the output goes to
    // replaceEmojiWithImg(..., allowMarkup = true) and RichText. It also keeps the importer
    // off the inline-<img> truncation path even for source that contains an <img> tag.
    // MarkdownFeatures(...) is needed because both names are values of the same enum, so
    // OR-ing them yields int rather than the QFlags type.
    doc.setMarkdown(markdown, QTextDocument::MarkdownFeatures(
                                  QTextDocument::MarkdownDialectGitHub
                                  | QTextDocument::MarkdownNoHTML));
    const QString full = doc.toHtml();

    // Strip the <html>/<head>/<body …> wrapper by index rather than regex: toHtml() emits a
    // fixed, machine-generated shape.
    auto bail = [&full](const char* why) {
        static bool warned = false;
        if (!warned) {
            warned = true;
            DIAG_WARN(APP, "MarkdownRenderer") << "QTextDocument::toHtml() no longer matches the expected "
                          "<html>/<body> shape (" << why << ") — returning the full document. "
                          "Rendered text will use QTextDocument's default font instead of the "
                          "theme font, ignoring the user's font-size setting. Usually means a "
                          "Qt upgrade changed toHtml(); update MarkdownRenderer::toHtml().";
        }
        return full;
    };

    const qsizetype bodyOpen = full.indexOf(QStringLiteral("<body"));
    if (bodyOpen < 0)
        return bail("no <body>");
    const qsizetype contentStart = full.indexOf('>', bodyOpen);
    if (contentStart < 0)
        return bail("unterminated <body>");
    const qsizetype bodyClose = full.lastIndexOf(QStringLiteral("</body>"));
    if (bodyClose < 0 || bodyClose <= contentStart)
        return bail("no </body>");

    return full.mid(contentStart + 1, bodyClose - contentStart - 1).trimmed();
}
