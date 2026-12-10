#pragma once

#include <QBuffer>
#include <QByteArray>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QString>

namespace PhotoScaling {

// A photo file decoded upright (its EXIF orientation applied) and scaled so its
// long side is at most longSidePx, re-encoded as JPEG (PNG when it has
// transparency). Empty when the file is larger than maxInputBytes, is not a
// readable image, or encodes larger than maxOutputBytes.
inline QByteArray scaledForKeeping(const QString& filePath, int longSidePx,
                                   qint64 maxInputBytes, qint64 maxOutputBytes)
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
    if (qMax(size.width(), size.height()) > longSidePx)
        reader.setScaledSize(size.scaled(longSidePx, longSidePx, Qt::KeepAspectRatio));
    const QImage image = reader.read();
    if (image.isNull())
        return {};
    QByteArray out;
    QBuffer buffer(&out);
    buffer.open(QIODevice::WriteOnly);
    const bool ok = image.hasAlphaChannel() ? image.save(&buffer, "PNG")
                                            : image.save(&buffer, "JPEG", 85);
    return ok && out.size() <= maxOutputBytes ? out : QByteArray();
}

} // namespace PhotoScaling
