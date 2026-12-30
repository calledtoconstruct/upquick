#include "bar/bar.h"
#include "bar/controller.h"
#include "lock.h"
#include "menu/catalog.h"

#include <QApplication>
#include <QObject>
#include <QTimer>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

#include <time.h>

namespace {

std::string one_line(std::string text)
{
    const auto cut = text.find_first_of("\r\n");
    if (cut != std::string::npos)
        text.resize(cut);
    if (text.size() > 256)
        text.resize(256);
    return text;
}

int wait_for_pick()
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
    while (std::chrono::steady_clock::now() < deadline) {
        std::string reply;
        if (upquick_take_runtime("pick-reply", &reply)) {
            while (!reply.empty() && (reply.back() == '\n' || reply.back() == '\r'))
                reply.pop_back();
            if (reply.empty())
                return 1;
            std::fputs(reply.c_str(), stdout);
            std::fputc('\n', stdout);
            return 0;
        }
        const struct timespec step{0, 50 * 1000 * 1000};
        nanosleep(&step, nullptr);
    }
    return 1;
}

int print_pick_reply(std::string reply)
{
    while (!reply.empty() && (reply.back() == '\n' || reply.back() == '\r'))
        reply.pop_back();
    if (reply.empty())
        return 1;
    std::fputs(reply.c_str(), stdout);
    std::fputc('\n', stdout);
    return 0;
}

int run_temporary_pick(const std::string &body)
{
    const auto process_start = std::chrono::steady_clock::now();
    int app_argc = 1;
    char name[] = "upquick";
    char *app_argv[] = {name, nullptr};
    QApplication app(app_argc, app_argv);
    QApplication::setApplicationName(QStringLiteral("upquick"));
    app.setQuitOnLastWindowClosed(false);
    UpQuickBar bar;
    DockController controller(&bar);
    if (!controller.start(process_start))
        return 1;
    if (!upquick_write_runtime("pick", body))
        return 1;

    std::string reply;
    bool got = false;
    QTimer timer;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
    QObject::connect(&timer, &QTimer::timeout, &app, [&]() {
        if (upquick_take_runtime("pick-reply", &reply)) {
            got = true;
            app.quit();
            return;
        }
        if (std::chrono::steady_clock::now() >= deadline)
            app.quit();
    });
    timer.start(50);
    app.exec();
    if (!got)
        return 1;
    return print_pick_reply(reply);
}

int signal_pick(const std::string &title)
{
    std::string stale;
    upquick_take_runtime("pick-reply", &stale);
    std::string body = one_line(title);
    body.push_back('\n');
    std::string line;
    int rows = 0;
    while (rows < 256 && std::getline(std::cin, line)) {
        line = one_line(line);
        if (line.empty())
            continue;
        body += line;
        body.push_back('\n');
        ++rows;
    }
    if (rows == 0)
        return 1;

    ProcessLock lock;
    bool busy = false;
    if (!lock.acquire_immediate(&busy)) {
        if (!busy) {
            std::fprintf(stderr, "upquick: lock busy\n");
            return 1;
        }
        if (!upquick_write_runtime("pick", body))
            return 1;
        return wait_for_pick();
    }
    return run_temporary_pick(body);
}

int signal_desk_edit()
{
    bool busy = false;
    ProcessLock lock;
    if (!lock.acquire_immediate(&busy)) {
        if (!busy) {
            std::fprintf(stderr, "upquick: lock busy\n");
            return 1;
        }
        if (!upquick_write_runtime("desk-edit", "1\n"))
            return 1;
        return 0;
    }
    std::fprintf(stderr, "upquick: no bar is running\n");
    return 1;
}

int signal_menu(const std::string &page)
{
    bool busy = false;
    ProcessLock lock;
    if (!lock.acquire_immediate(&busy)) {
        if (!busy) {
            std::fprintf(stderr, "upquick: lock busy\n");
            return 1;
        }
        const std::string token = page.empty() || menu_page_name(page) || tool_page_name(page) ? page : "main";
        if (!upquick_write_runtime("menu", token + "\n"))
            return 1;
        return 0;
    }
    const auto process_start = std::chrono::steady_clock::now();
    int app_argc = 1;
    char name[] = "upquick";
    char *app_argv[] = {name, nullptr};
    QApplication app(app_argc, app_argv);
    QApplication::setApplicationName(QStringLiteral("upquick"));
    app.setQuitOnLastWindowClosed(false);
    UpQuickBar bar;
    DockController controller(&bar);
    if (!controller.start(process_start))
        return 1;
    const std::string token = page.empty() || menu_page_name(page) || tool_page_name(page) ? page : "main";
    controller.open_page(token);
    return app.exec();
}

} // namespace

int main(int argc, char **argv)
{
    const auto process_start = std::chrono::steady_clock::now();
    setenv("QT_QPA_PLATFORM", "xcb", 1);
    setenv("QT_FONT_DPI", "96", 1);
    setenv("QT_SCALE_FACTOR", "1", 1);
    QCoreApplication::setAttribute(Qt::AA_Use96Dpi);

    enum class Mode { Bar, Menu, Pick, DeskEdit };
    Mode mode = Mode::Bar;
    std::string extra;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i] == nullptr ? std::string() : std::string(argv[i]);
        if (arg == "--menu") {
            mode = Mode::Menu;
            if (i + 1 < argc && argv[i + 1] != nullptr && argv[i + 1][0] != '-')
                extra = argv[++i];
        } else if (arg == "--pick") {
            mode = Mode::Pick;
            if (i + 1 < argc && argv[i + 1] != nullptr)
                extra = argv[++i];
        } else if (arg == "--desk-edit") {
            mode = Mode::DeskEdit;
        }
    }
    if (mode == Mode::Pick)
        return signal_pick(extra);
    if (mode == Mode::Menu)
        return signal_menu(extra);
    if (mode == Mode::DeskEdit)
        return signal_desk_edit();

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
