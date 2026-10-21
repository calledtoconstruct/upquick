#include "bar/controller.h"

#include "bar/bar.h"
#include "bar/pin_query.h"
#include "bar/placement.h"
#include "bar/strut.h"
#include "x11/outputs.h"

#include <QtGui/qguiapplication_platform.h>
#include <QApplication>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <xcb/randr.h>
#include <xcb/xcb.h>

namespace {

constexpr auto kMapBudget = std::chrono::milliseconds(500);

std::string startup_pin(std::chrono::steady_clock::time_point process_start, int *unreaped_pid)
{
    if (unreaped_pid != nullptr)
        *unreaped_pid = -1;
    const auto deadline = process_start + kMapBudget;
    const char *monitor = std::getenv("MONITOR");
    const std::string env = monitor == nullptr ? std::string() : std::string(monitor);
    if (!env.empty())
        return env;

    const std::string xrandr = executable_path("xrandr");
    if (xrandr.empty() || std::chrono::steady_clock::now() >= deadline)
        return {};

    const ProcessCapture captured = capture_process_output(xrandr, {xrandr, "--query"}, deadline);
    if (unreaped_pid != nullptr)
        *unreaped_pid = captured.unreaped_pid;
    return monitor_pin("", true, captured.text);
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
    reap_pin_child();
    if (!filter_installed_ || qApp == nullptr)
        return;
    qApp->removeNativeEventFilter(this);
    filter_installed_ = false;
}

void DockController::reap_pin_child()
{
    if (pin_child_ <= 0)
        return;
    if (reap_child_nowait(pin_child_))
        pin_child_ = -1;
}

bool DockController::start(std::chrono::steady_clock::time_point process_start)
{
    int unreaped = -1;
    pin_ = startup_pin(process_start, &unreaped);
    pin_child_ = unreaped;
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
    reap_pin_child();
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
