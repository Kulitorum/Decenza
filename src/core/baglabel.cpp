#include "baglabel.h"
#include "beanimagekey.h"
#include "photoscaling.h"
#include "producturl.h"
#include <ReadBarcode.h>

BagLabel BagLabel::read(const QStringList& files)
{
    BagLabel result;
    if (files.size() > 2) return {};
    for (const auto& file : files) {
        const auto image = PhotoScaling::readWithin(file, {2048, 2048}, BeanImageKey::MaxImportBytes);
        if (image.isNull()) return {};

        // Let ZXing compute luminance. Qt's grayscale path applies an ICC
        // transform (Qt 6.12.1 qimage_conversions.cpp:1442–1451) that crashed
        // on a wide-color iPhone JPEG. Keep the original for the AI copy.
        const auto rgba = image.convertToFormat(QImage::Format_RGBA8888);
        if (rgba.isNull()) return {};
        using namespace ZXing;
        const ImageView view(rgba.constBits(), rgba.width(), rgba.height(), ImageFormat::RGBA,
                             int(rgba.bytesPerLine()));
        ReaderOptions options;
        options.setFormats(BarcodeFormat::QRCode | BarcodeFormat::UPCA | BarcodeFormat::EAN13);
        for (const auto& code : ReadBarcodes(view, options)) {
            if (!code.isValid()) continue;
            auto text = QString::fromStdString(code.text());
            if (code.format() == BarcodeFormat::QRCode) {
                const auto url = ProductUrl::validatedHttps(text);
                if (!url.isEmpty()) result.codes.insert("qrUrl", url);
            } else {
                if (text.size() == 13 && text.startsWith('0')) text.remove(0, 1);
                result.codes.insert("barcode", text);
            }
        }
        const auto bytes = PhotoScaling::encoded(image, "JPEG");
        if (bytes.isEmpty() || bytes.size() > BeanImageKey::MaxPhotoBytes) return {};
        result.photos.append(bytes);
    }
    return result;
}
