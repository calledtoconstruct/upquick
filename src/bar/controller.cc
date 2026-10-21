#include "bar/controller.h"

#include "bar/bar.h"
#include "bar/placement.h"
#include "bar/strut.h"
#include "x11/outputs.h"

#include <QtGui/qguiapplication_platform.h>
#include <QApplication>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <xcb/randr.h>
#include <xcb/xcb.h>

namespace {

bool executable_on_path(const char *name)
{
    const char *path = std::getenv("PATH");
    if (path == nullptr || name == nullptr || name[0] == '\0')
        return false;
    std::string directory;
    const char *cursor = path;
    const auto matches = [&](const std::string &dir) {
        if (dir.empty())
            return false;
        const std::string full = dir + "/" + name;
        return access(full.c_str(), X_OK) == 0;
    };
    while (*cursor != '\0') {
        if (*cursor == ':') {
            if (matches(directory))
                return true;
            directory.clear();
        } else {
            directory.push_back(*cursor);
        }
        ++cursor;
    }
    return matches(directory);
}

std::string xrandr_query_text()
{
    int pipe_fd[2];
    if (pipe(pipe_fd) != 0)
        return {};
    const pid_t pid = fork();
    if (pid < 0) {
        close(pipe_fd[0]);
        close(pipe_fd[1]);
        return {};
    }
    if (pid == 0) {
        if (dup2(pipe_fd[1], STDOUT_FILENO) < 0)
            _exit(127);
        const int devnull = open("/dev/null", O_WRONLY | O_CLOEXEC);
        if (devnull >= 0)
            dup2(devnull, STDERR_FILENO);
        close(pipe_fd[0]);
        close(pipe_fd[1]);
        execlp("xrandr", "xrandr", "--query", static_cast<char *>(nullptr));
        _exit(127);
    }
    close(pipe_fd[1]);

    std::string output;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(400);
    bool timed_out = false;
    for (;;) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0) {
            timed_out = true;
            break;
        }
        pollfd pfd{};
        pfd.fd = pipe_fd[0];
        pfd.events = POLLIN;
        const int ready = poll(&pfd, 1, static_cast<int>(left.count()));
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            timed_out = true;
            break;
        }
        if (ready == 0) {
            timed_out = true;
            break;
        }
        char buffer[1024];
        const ssize_t count = read(pipe_fd[0], buffer, sizeof buffer);
        if (count > 0)
            output.append(buffer, static_cast<std::size_t>(count));
        else
            break;
    }
    close(pipe_fd[0]);

    int status = 0;
    if (timed_out) {
        kill(pid, SIGKILL);
        waitpid(pid, &status, 0);
        return {};
    }
    waitpid(pid, &status, 0);
    return output;
}

std::string startup_pin()
{
    const char *monitor = std::getenv("MONITOR");
    const std::string env = monitor == nullptr ? std::string() : std::string(monitor);
    const bool on_path = executable_on_path("xrandr");
    std::string query;
    if (env.empty() && on_path)
        query = xrandr_query_text();
    return monitor_pin(env, on_path, query);
}

bool same_output(const Output &output, const std::string &name, int x, int y, int width, int height)
{
    return output.name == name && output.x == x && output.y == y && output.width == width
        && output.height == height;
}

} // namespace

DockController::DockController(UpQuickBar *bar)
    : bar_(bar)
{
}

DockController::~DockController()
{
    if (!filter_installed_ || qApp == nullptr)
        return;
    qApp->removeNativeEventFilter(this);
    filter_installed_ = false;
}

bool DockController::start()
{
    pin_ = startup_pin();
    auto *x11 = qApp->nativeInterface<QNativeInterface::QX11Application>();
    if (x11 == nullptr || x11->connection() == nullptr) {
        std::fprintf(stderr, "upquick: no xcb connection\n");
        return false;
    }
    if (!filter_installed_) {
        qApp->installNativeEventFilter(this);
        filter_installed_ = true;
    }
    apply();
    return true;
}

void DockController::apply()
{
    if (applying_) {
        apply_again_ = true;
        return;
    }
    applying_ = true;
    do {
        apply_again_ = false;
        apply_pass();
    } while (apply_again_);
    applying_ = false;
}

void DockController::apply_pass()
{
    auto *x11 = qApp->nativeInterface<QNativeInterface::QX11Application>();
    xcb_connection_t *connection = x11 == nullptr ? nullptr : x11->connection();
    const xcb_window_t root = connection == nullptr
        ? XCB_NONE
        : root_window(connection, screen_number_from_display(std::getenv("DISPLAY")));

    if (connection != nullptr && root != XCB_NONE && !randr_selected_) {
        randr_base_ = randr_event_base(connection);
        select_randr_input(connection, root);
        randr_selected_ = true;
    }

    const std::vector<Output> outputs = connection == nullptr
        ? std::vector<Output>()
        : randr_outputs(connection, root);
    const std::optional<Output> selected = select_output(pin_, outputs);
    if (!selected || selected->width <= 0) {
        const bool was_mapped = bar_->is_mapped();
        bar_->unmap_dock();
        if (was_mapped)
            std::fprintf(stderr, "upquick: unmap\n");
        if (!saw_no_output_) {
            std::fprintf(stderr, "upquick: no connected output\n");
            saw_no_output_ = true;
        }
        have_output_ = false;
        return;
    }

    saw_no_output_ = false;
    if (have_output_ && bar_->is_mapped()
        && same_output(*selected, output_name_, x_, y_, width_, height_)) {
        return;
    }

    const bool was_mapped = bar_->is_mapped();
    if (!bar_->place_on(selected->x, selected->y, selected->width))
        return;

    have_output_ = true;
    output_name_ = selected->name;
    x_ = selected->x;
    y_ = selected->y;
    width_ = selected->width;
    height_ = selected->height;
    if (!was_mapped) {
        const StrutPartial strut = strut_partial(selected->x, selected->y, selected->width);
        std::fprintf(stderr,
                     "upquick: map output=%s x=%d y=%d width=%d height=%d strut_top=%d\n",
                     selected->name.c_str(), selected->x, selected->y, selected->width,
                     kBarHeightPx, strut.top);
    }
}

bool DockController::nativeEventFilter(const QByteArray &eventType, void *message, qintptr *)
{
    if (eventType != "xcb_generic_event_t" || randr_base_ < 0 || message == nullptr)
        return false;
    auto *event = static_cast<xcb_generic_event_t *>(message);
    const uint8_t code = event->response_type & 0x7f;
    bool relevant = false;
    if (code == static_cast<uint8_t>(randr_base_ + XCB_RANDR_SCREEN_CHANGE_NOTIFY)) {
        relevant = true;
    } else if (code == static_cast<uint8_t>(randr_base_ + XCB_RANDR_NOTIFY)) {
        auto *notify = reinterpret_cast<xcb_randr_notify_event_t *>(event);
        relevant = notify->subCode == XCB_RANDR_NOTIFY_OUTPUT_CHANGE
            || notify->subCode == XCB_RANDR_NOTIFY_CRTC_CHANGE;
    }
    if (relevant)
        apply();
    return false;
}
