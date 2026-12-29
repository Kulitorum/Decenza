#pragma once

#include <QUrl>

namespace ProductUrl {
inline QString validatedHttps(const QString& raw)
{
    const QString text = raw.trimmed();
    if (text.size() > 4096 || !text.startsWith("https://")) return {};
    const QUrl url(text, QUrl::StrictMode);
    return url.isValid() && !url.host().isEmpty() && url.userInfo().isEmpty() ? text : QString();
}
}
