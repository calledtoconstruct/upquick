#pragma once

#include <QImage>
#include <QString>

// A theme background is larger than the 1 MiB plugin-PNG cap. Load it without
// leaving that cap raised.
QImage load_background_file(const QString &path);
