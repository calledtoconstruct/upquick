#include "menu/background.h"

#include <QImageReader>

QImage load_background_file(const QString &path)
{
    const int previous = QImageReader::allocationLimit();
    constexpr int kBackgroundMiB = 64;
    const bool raised = previous > 0 && previous < kBackgroundMiB;
    if (raised)
        QImageReader::setAllocationLimit(kBackgroundMiB);
    QImageReader reader(path);
    reader.setAutoTransform(true);
    QImage image = reader.read();
    if (raised)
        QImageReader::setAllocationLimit(previous);
    return image;
}
