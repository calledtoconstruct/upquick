#include "loader/png.h"

#include "loader/loader.h"

#include <QBuffer>
#include <cstring>
#include <QByteArray>
#include <QImage>
#include <QImageReader>

bool decode_png_asset(const std::string &bytes, int *width, int *height,
                      std::vector<unsigned char> *rgba)
{
    if (width == nullptr || height == nullptr || rgba == nullptr)
        return false;
    *width = 0;
    *height = 0;
    rgba->clear();
    if (bytes.size() > kPngCap || !png_ihdr_ok(bytes))
        return false;
    // 1 MiB. Never 0: that disables Qt's allocation limit.
    QImageReader::setAllocationLimit(1);
    QByteArray data(bytes.data(), static_cast<int>(bytes.size()));
    QBuffer buffer(&data);
    if (!buffer.open(QIODevice::ReadOnly))
        return false;
    QImageReader reader(&buffer, "png");
    reader.setAutoTransform(false);
    const QImage image = reader.read();
    if (image.isNull())
        return false;
    if (image.width() < 1 || image.height() < 1 || image.width() > 256 || image.height() > 256)
        return false;
    const QImage converted = image.convertToFormat(QImage::Format_RGBA8888);
    if (converted.isNull() || converted.width() != image.width() || converted.height() != image.height())
        return false;
    rgba->resize(static_cast<std::size_t>(converted.width()) * static_cast<std::size_t>(converted.height())
                 * 4);
    for (int y = 0; y < converted.height(); ++y) {
        const unsigned char *row = converted.constScanLine(y);
        if (row == nullptr)
            return false;
        const std::size_t offset = static_cast<std::size_t>(y) * static_cast<std::size_t>(converted.width()) * 4;
        std::memcpy(rgba->data() + offset, row, static_cast<std::size_t>(converted.width()) * 4);
    }
    *width = converted.width();
    *height = converted.height();
    return true;
}
