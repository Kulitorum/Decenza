#pragma once

#include <QObject>
#include <QString>
#include <QtQmlIntegration/qqmlintegration.h>

// Markdown -> HTML, so QML can render markdown AND emoji in the same block of text.
//
// A thin adapter over Qt's own markdown parser (QTextDocument::setMarkdown, backed by
// md4c) that fixes an ORDERING problem: Qt's Markdown importer truncates the rest of the
// document at an inline <img> tag (QTBUG-134796). Verified on Qt 6.11.1 with a
// resolvable image:
//
//     "hi <img src=...> there"                   -> "hi"
//     "**<img src=...> Recipes** …\n\n- a\n- b"   -> ""   (whole document lost)
//
// The app rewrites emoji to bundled <img> tags to keep colour glyphs away from the
// platform text renderer (which crashes the render thread on macOS). Doing that AFTER
// the parse means the parser never sees an <img>:
//
//     markdown --[Qt parser]--> HTML --[Theme.replaceEmojiWithImg]--> HTML with emoji
//                                                                     |
//                                                          Text { textFormat: RichText }
//
// Markdown's own image syntax (`![alt](url)`) survives the parser, but carries no
// width/height, so a 36x36 Twemoji SVG renders triple-height in 12px text and markdown
// has no syntax to size it. Going through HTML lets the emoji carry explicit dimensions.
class MarkdownRenderer : public QObject {
    Q_OBJECT

    // Engine-constructed rather than published from main() (see EmojiAssets); it holds no
    // members, so a per-engine instance costs nothing.
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit MarkdownRenderer(QObject* parent = nullptr) : QObject(parent) {}

    // Returns the BODY CONTENT only — the <html>/<head>/<body> wrapper is dropped.
    //
    // That wrapper matters: QTextDocument::toHtml() bakes the document's default font into
    // `<body style="font-family:…; font-size:13pt">`, which would override the QML element's
    // own font and ignore the user's font-size settings. It emits no colour, so the theme's
    // text colour still applies once the wrapper is gone.
    //
    // Safe to pass through replaceEmojiWithImg() with allowMarkup=true, for TWO reasons
    // that both have to hold: toHtml() escapes text content, AND the parse runs with
    // MarkdownNoHTML, since Qt's default GitHub dialect would turn an untrusted `<a href>`
    // into a real link (tst_markdownrenderer.cpp pins it).
    Q_INVOKABLE QString toHtml(const QString& markdown) const;
};
