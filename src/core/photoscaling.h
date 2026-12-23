#pragma once

#include <QBuffer>
#include <QByteArray>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QSize>
#include <QString>

namespace PhotoScaling {

// Null when the file is larger than maxInputBytes or is not a readable image.
// A vector image is drawn at the size of `bounds`; a smaller photo is not enlarged.
inline QImage readWithin(const QString& filePath, QSize bounds, qint64 maxInputBytes)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly) || file.size() > maxInputBytes)
        return {};
    QImageReader reader(&file);
    reader.setAutoTransform(true);
    // size() and the scaling are in the file's own orientation; the rotation is
    // applied after (Qt 6.12, qtbase/src/gui/image/qimagereader.cpp:834-843, 1272-1273).
    const QSize size = reader.size();
    if (!size.isValid())
        return {};
    if (reader.transformation().testFlag(QImageIOHandler::TransformationRotate90))
        bounds.transpose();
    if (reader.format() == "svg" || size.width() > bounds.width() || size.height() > bounds.height())
        reader.setScaledSize(size.scaled(bounds, Qt::KeepAspectRatio).expandedTo({1, 1}));
    return reader.read();
}

inline QByteArray encoded(const QImage& image, const char* format)
{
    QByteArray out;
    QBuffer buffer(&out);
    buffer.open(QIODevice::WriteOnly);
    return image.save(&buffer, format, qstrcmp(format, "JPEG") == 0 ? 85 : -1) ? out : QByteArray();
}

// Empty when the file is not usable (readWithin) or encodes larger than maxOutputBytes.
inline QByteArray scaledForKeeping(const QString& filePath, int longSidePx,
                                   qint64 maxInputBytes, qint64 maxOutputBytes)
{
    const QImage image = readWithin(filePath, {longSidePx, longSidePx}, maxInputBytes);
    if (image.isNull())
        return {};
    const QByteArray out = encoded(image, image.hasAlphaChannel() ? "PNG" : "JPEG");
    return out.size() <= maxOutputBytes ? out : QByteArray();
}

// A layout widget's picture as a data: URL, small enough to live in the layout JSON.
// PNG when it fits, since JPEG smears a logo's edges. Empty when the file is not usable.
inline constexpr QSize WidgetImageBounds{960, 240};
inline constexpr qsizetype WidgetImageMaxBytes = 48 * 1024;
inline QString widgetImageDataUrl(const QString& filePath, qint64 maxInputBytes)
{
    QImage image = readWithin(filePath, WidgetImageBounds, maxInputBytes);
    while (!image.isNull()) {
        const char* mime = "image/png";
        QByteArray out = encoded(image, "PNG");
        if (out.size() > WidgetImageMaxBytes && !image.hasAlphaChannel()) {
            mime = "image/jpeg";
            out = encoded(image, "JPEG");
        }
        if (out.isEmpty())
            return {};
        if (out.size() <= WidgetImageMaxBytes)
            return QStringLiteral("data:%1;base64,%2")
                .arg(QLatin1String(mime), QLatin1String(out.toBase64()));
        image = image.scaled(image.size() * 3 / 4, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    return {};
}

} // namespace PhotoScaling
