#include "bar/bar.h"
#include "bar/controller.h"
#include "lock.h"

#include <QApplication>

#include <chrono>
#include <cstdio>
#include <cstdlib>

int main(int argc, char **argv)
{
    const auto process_start = std::chrono::steady_clock::now();
    // Version 1 is 96 DPI, scale 1. The dock is 32 physical pixels.
    setenv("QT_QPA_PLATFORM", "xcb", 1);
    setenv("QT_FONT_DPI", "96", 1);
    setenv("QT_SCALE_FACTOR", "1", 1);
    QCoreApplication::setAttribute(Qt::AA_Use96Dpi);

    ProcessLock lock;
    if (!lock.acquire()) {
        std::fprintf(stderr, "upquick: lock busy\n");
        return 1;
    }

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("upquick"));
    app.setQuitOnLastWindowClosed(false);

    UpQuickBar bar;
    DockController controller(&bar);
    if (!controller.start(process_start))
        return 1;
    return app.exec();
}
