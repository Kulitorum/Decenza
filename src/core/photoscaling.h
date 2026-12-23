#pragma once

#include <QBuffer>
#include <QByteArray>
#include <QColorSpace>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QSize>
#include <QString>
#include <QStringView>
#include <QXmlStreamReader>

namespace PhotoScaling {

// Qt ignores the declared type and decodes by content, so an SVG labelled image/png would load
// as an SVG with files of its own (Qt 6.12, qtsvg/src/svg/qsvghandler.cpp:1961-1967).
inline bool isEmbeddedPhoto(QStringView href)
{
    const QByteArray url = href.trimmed().toUtf8();
    const qsizetype comma = url.indexOf(',');
    if (comma < 0 || url.contains('%') || !url.startsWith("data:image/")
        || !url.first(comma).endsWith(";base64"))
        return false;
    QByteArray picture = QByteArray::fromBase64(url.sliced(comma + 1));
    QBuffer buffer(&picture);
    QImageReader reader(&buffer);
    const QByteArray format = reader.format();
    // It must decode: Qt opens the whole link as a file path when it does not (:1970-1981).
    return (format == "png" || format == "jpeg" || format == "webp" || format == "gif")
        && !reader.read().isNull();
}

// Qt opens whatever file or network share an SVG's <image> names
// (Qt 6.12, qtsvg/src/svg/qsvghandler.cpp:1970-1983) or its xml-stylesheet instruction names
// (:4205-4239), so only embedded pictures and no stylesheets pass.
inline bool svgIsSelfContained(QIODevice& svg)
{
    QXmlStreamReader xml(&svg);
    while (!xml.atEnd()) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::ProcessingInstruction
            && xml.processingInstructionTarget() == QLatin1String("xml-stylesheet"))
            return false;
        if (token != QXmlStreamReader::StartElement || xml.name() != QLatin1String("image"))
            continue;
        const auto attributes = xml.attributes();
        for (const auto& attribute : attributes) {
            if (attribute.name() == QLatin1String("href") && !isEmbeddedPhoto(attribute.value()))
                return false;
        }
    }
    return !xml.hasError() && svg.seek(0);
}

// Null when the file is larger than maxInputBytes or is not a readable image.
// A vector image is drawn at the size of `bounds`; a smaller photo is not enlarged.
inline QImage readWithin(const QString& filePath, QSize bounds, qint64 maxInputBytes)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly) || file.size() > maxInputBytes)
        return {};
    QImageReader reader(&file);
    reader.setAutoTransform(true);
    // By content, as QImageReader decides it: the name may say .png.
    const QByteArray format = reader.format();
    if (format == "svgz" || (format == "svg" && !svgIsSelfContained(file)))
        return {};
    // size() and the scaling are in the file's own orientation; the rotation is
    // applied after (Qt 6.12, qtbase/src/gui/image/qimagereader.cpp:834-843, 1272-1273).
    const QSize size = reader.size();
    if (!size.isValid())
        return {};
    if (reader.transformation().testFlag(QImageIOHandler::TransformationRotate90))
        bounds.transpose();
    if (format == "svg" || size.width() > bounds.width() || size.height() > bounds.height())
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
    if (image.isNull())
        return {};
    if (image.colorSpace().isValid())
        image.convertToColorSpace(QColorSpace::SRgb);
    image.convertTo(image.hasAlphaChannel() ? QImage::Format_ARGB32 : QImage::Format_RGB32);
    // Pixels only: a PNG keeps its text and colour profile, which alone can exceed the limit.
    image = QImage(image.constBits(), image.width(), image.height(), image.bytesPerLine(),
                   image.format()).copy();
    for (;;) {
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
}

} // namespace PhotoScaling
