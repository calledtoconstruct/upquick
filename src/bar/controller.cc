#include "bar/controller.h"

#include "bar/bar.h"
#include "bar/pin_query.h"
#include "bar/placement.h"
#include "bar/strut.h"
#include "data/pulse.h"
#include "x11/outputs.h"

#include <QtGui/qguiapplication_platform.h>
#include <QApplication>
#include <QTimer>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <poll.h>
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

std::string property_string(xcb_connection_t *connection, xcb_window_t root, xcb_atom_t atom)
{
    if (connection == nullptr || root == XCB_NONE || atom == XCB_ATOM_NONE)
        return {};
    xcb_get_property_cookie_t cookie =
        xcb_get_property(connection, 0, root, atom, XCB_GET_PROPERTY_TYPE_ANY, 0, 1024);
    xcb_get_property_reply_t *reply = xcb_get_property_reply(connection, cookie, nullptr);
    if (reply == nullptr)
        return {};
    std::string path;
    const int length = xcb_get_property_value_length(reply);
    if (length > 0) {
        const char *value = static_cast<const char *>(xcb_get_property_value(reply));
        path.assign(value, value + length);
        while (!path.empty() && (path.back() == '\0' || path.back() == '\n'))
            path.pop_back();
    }
    std::free(reply);
    return path;
}

// The socket path is not a snapshot field. Reading the atom does not connect.
std::string i3_socket_path(xcb_connection_t *connection, xcb_window_t root)
{
    std::string path;
    if (connection != nullptr && root != XCB_NONE) {
        const char *name = "I3_SOCKET_PATH";
        xcb_intern_atom_cookie_t cookie =
            xcb_intern_atom(connection, 1, static_cast<std::uint16_t>(std::strlen(name)), name);
        xcb_intern_atom_reply_t *atom = xcb_intern_atom_reply(connection, cookie, nullptr);
        if (atom != nullptr) {
            path = property_string(connection, root, atom->atom);
            std::free(atom);
        }
    }
    if (!path.empty())
        return path;
    const char *env = std::getenv("I3_SOCKET_PATH");
    if (env == nullptr)
        return {};
    return env;
}

} // namespace

DockController::DockController(UpQuickBar *bar)
    : bar_(bar)
    , pulse_(new PulseVolume)
{
    if (bar_ == nullptr)
        return;
    bar_->set_actions(this);
    surface_ = new UpQuickSurface(bar_);
    surface_->set_host(this);
}

DockController::~DockController()
{
    stop_timers();
    if (surface_ != nullptr) {
        surface_->unmap_popup();
        surface_->set_host(nullptr);
        surface_ = nullptr;
    }
    reap_pin_child();
    i3_.close();
    delete pulse_;
    pulse_ = nullptr;
    if (!filter_installed_ || qApp == nullptr)
        return;
    qApp->removeNativeEventFilter(this);
    filter_installed_ = false;
}

void DockController::stop_timers()
{
    for (QTimer *timer : timers_)
        delete timer;
    timers_.clear();
    timers_started_ = false;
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
    load_samples();
    apply();
    if (pulse_ != nullptr)
        pulse_->start();
    try_i3();
    start_timers();
    return true;
}

void DockController::load_samples()
{
    theme_ = default_theme(1);
    volume_ = volume_pending(++volume_seq_);
    i3_snapshot_ = i3_pending(++i3_seq_);
    sample_time();
    sample_cpu_memory();
    sample_network();
    sample_battery();
    sample_disk();
}

void DockController::publish()
{
    if (bar_ == nullptr)
        return;
    BarFacts facts;
    facts.time = time_;
    facts.battery = battery_;
    facts.cpu = cpu_;
    facts.memory = memory_;
    facts.disk = disk_;
    facts.network = network_;
    facts.volume = volume_;
    facts.i3 = i3_snapshot_;
    facts.theme = theme_;
    facts.weather_available = false;
    const BarRow row = build_bar_row(facts);
    bar_->set_row(row);
    if (surface_ != nullptr)
        surface_->set_theme(row.background, row.accent);
}

void DockController::sample_time()
{
    time_ = time_now(++time_seq_);
    actions_.reap();
    publish();
}

void DockController::sample_cpu_memory()
{
    const CpuTimes times = read_cpu_times();
    if (times.ok) {
        if (have_cpu_times_)
            cpu_ = cpu_from_percent(cpu_percent_delta(cpu_times_, times), ++cpu_seq_);
        else
            cpu_ = cpu_from_percent(0, ++cpu_seq_);
        cpu_times_ = times;
        have_cpu_times_ = true;
    }
    memory_ = read_memory(++memory_seq_);
    publish();
}

void DockController::sample_network()
{
    network_ = read_network(++network_seq_);
    publish();
}

void DockController::sample_battery()
{
    battery_ = read_battery(++battery_seq_);
    publish();
}

void DockController::sample_disk()
{
    disk_ = read_disk(++disk_seq_);
    publish();
}

void DockController::note_i3()
{
    if (i3_.fullscreen() && surface_ != nullptr)
        surface_->unmap_popup();
    if (i3_.phase() == I3Phase::Up) {
        I3Snapshot snapshot;
        snapshot.seq = ++i3_seq_;
        snapshot.available = true;
        snapshot.mode = i3_.mode().empty() ? "default" : i3_.mode();
        snapshot.workspaces = i3_.workspaces();
        i3_snapshot_ = snapshot;
        return;
    }
    if (i3_.phase() == I3Phase::Down)
        i3_snapshot_ = i3_down(++i3_seq_);
}

void DockController::poll_inputs()
{
    if (pulse_ != nullptr) {
        pulse_->iterate();
        if (pulse_->generation() != pulse_generation_) {
            pulse_generation_ = pulse_->generation();
            if (pulse_->pending())
                volume_ = volume_pending(++volume_seq_);
            else
                volume_ = volume_snapshot(pulse_->sink(), ++volume_seq_);
            publish();
        }
    }
    if (i3_.fd() >= 0) {
        pollfd wait{};
        wait.fd = i3_.fd();
        wait.events = POLLIN;
        if (poll(&wait, 1, 0) > 0)
            i3_.on_readable();
    }
    if (i3_.generation() != i3_generation_) {
        i3_generation_ = i3_.generation();
        note_i3();
        publish();
    }
}

void DockController::try_i3()
{
    if (i3_.fd() >= 0 || qApp == nullptr)
        return;
    auto *x11 = qApp->nativeInterface<QNativeInterface::QX11Application>();
    xcb_connection_t *connection = x11 == nullptr ? nullptr : x11->connection();
    const xcb_window_t root = connection == nullptr
        ? XCB_NONE
        : root_window(connection, screen_number_from_display(std::getenv("DISPLAY")));
    const std::string path = i3_socket_path(connection, root);
    if (path.empty())
        return;
    i3_.connect_path(path);
}

void DockController::start_timers()
{
    if (timers_started_ || bar_ == nullptr)
        return;
    timers_started_ = true;
    auto every = [this](int ms, void (DockController::*method)()) {
        auto *timer = new QTimer(bar_);
        timer->setTimerType(Qt::CoarseTimer);
        timer->setInterval(ms);
        QObject::connect(timer, &QTimer::timeout, bar_, [this, method]() { (this->*method)(); });
        timer->start();
        timers_.push_back(timer);
    };
    every(1000, &DockController::sample_time);
    every(5000, &DockController::sample_cpu_memory);
    every(10000, &DockController::sample_network);
    every(30000, &DockController::sample_battery);
    every(60000, &DockController::sample_disk);
    every(100, &DockController::poll_inputs);
    every(5000, &DockController::try_i3);
}

void DockController::run_command(const std::string &id)
{
    actions_.run(id, passwd_home());
}

void DockController::focus_workspace(const std::string &name)
{
    i3_.focus(name);
}

void DockController::scroll_workspace(int direction)
{
    if (!i3_snapshot_.available)
        return;
    const std::string name = workspace_scroll_name(i3_snapshot_.workspaces, direction);
    if (!name.empty())
        i3_.focus(name);
}

void DockController::close_popup()
{
    if (surface_ != nullptr)
        surface_->close_popup();
}

void DockController::modules_painted(const std::vector<ModuleSpan> &modules)
{
    if (surface_ == nullptr || !have_output_)
        return;
    PopupPlace place;
    place.output_x = x_;
    place.output_y = y_;
    place.output_width = width_;
    place.output_height = height_;
    place.modules = modules;
    for (ModuleSpan &span : place.modules) {
        span.x += x_;
        span.y += y_;
    }
    surface_->set_place(place);
}

void DockController::popup_changed(const std::string &module_id, bool mapped)
{
    if (bar_ == nullptr)
        return;
    bar_->set_popup_module(mapped ? module_id : std::string());
}

void DockController::sync_place()
{
    if (bar_ == nullptr)
        return;
    modules_painted(bar_->module_rects());
    if (surface_ == nullptr || bar_->internalWinId() == 0)
        return;
    surface_->set_bar_window(static_cast<xcb_window_t>(bar_->internalWinId()));
}

void DockController::scroll_volume(int direction)
{
    if (pulse_ == nullptr || direction == 0)
        return;
    VolumeSink sink = pulse_->sink();
    if (!sink.present)
        return;
    volume_change(&sink, direction > 0 ? 5 : -5);
    pulse_->set_local(sink);
    pulse_->apply(sink);
    volume_ = volume_snapshot(sink, ++volume_seq_);
    pulse_generation_ = pulse_->generation();
    publish();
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
        if (surface_ != nullptr)
            surface_->unmap_popup();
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

    if (surface_ != nullptr)
        surface_->unmap_popup();

    const bool was_mapped = bar_->is_mapped();
    if (!bar_->place_on(selected->x, selected->y, selected->width))
        return;

    have_output_ = true;
    output_name_ = selected->name;
    x_ = selected->x;
    y_ = selected->y;
    width_ = selected->width;
    height_ = selected->height;
    sync_place();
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
