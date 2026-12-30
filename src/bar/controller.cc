#include "bar/controller.h"

#include "bar/bar.h"
#include "bar/pin_query.h"
#include "bar/placement.h"
#include "bar/strut.h"
#include "data/json.h"
#include "data/pulse.h"
#include "data/weather_client.h"
#include "js/runtime.h"
#include "data/requests.h"
#include "loader/loader.h"
#include "loader/png.h"
#include "menu/catalog.h"
#include "menu/window.h"
#include "x11/outputs.h"

#include <QProcess>

#include <QtGui/qguiapplication_platform.h>
#include <QApplication>
#include <QEvent>
#include <QImageReader>
#include <QMouseEvent>
#include <QPointF>
#include <QObject>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iterator>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>
#include <sys/stat.h>
#include <signal.h>
#include <unistd.h>
#include <xcb/randr.h>
#include <xcb/xcb.h>

namespace {

constexpr auto kMapBudget = std::chrono::milliseconds(500);
constexpr int kWeatherIntervalMs = 30 * 60 * 1000;

CivilTime civil_from(const TimeSnapshot &time)
{
    CivilTime civil;
    civil.year = time.year;
    civil.month = time.month;
    civil.day = time.day;
    civil.hour = time.hour;
    civil.minute = time.minute;
    civil.epoch_ms = time.epoch_ms;
    return civil;
}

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

std::vector<int> disk_terminal_pids()
{
    std::vector<int> pids;
    DIR *dir = ::opendir("/proc");
    if (dir == nullptr)
        return pids;
    const uid_t uid = ::getuid();
    while (const dirent *entry = ::readdir(dir)) {
        if (entry->d_name[0] < '1' || entry->d_name[0] > '9')
            continue;
        const std::string proc = std::string("/proc/") + entry->d_name;
        struct stat st {};
        if (::stat(proc.c_str(), &st) != 0 || st.st_uid != uid)
            continue;
        const int fd = ::open((proc + "/cmdline").c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            continue;
        char buf[4096];
        const ssize_t n = ::read(fd, buf, sizeof buf);
        ::close(fd);
        if (n <= 0)
            continue;
        if (!disk_terminal_cmdline(std::string(buf, static_cast<std::size_t>(n))))
            continue;
        const int pid = std::atoi(entry->d_name);
        if (pid > 0)
            pids.push_back(pid);
    }
    ::closedir(dir);
    return pids;
}

xcb_atom_t intern_atom(xcb_connection_t *connection, const char *name)
{
    if (connection == nullptr || name == nullptr)
        return XCB_ATOM_NONE;
    xcb_intern_atom_cookie_t cookie =
        xcb_intern_atom(connection, 0, static_cast<std::uint16_t>(std::strlen(name)), name);
    xcb_intern_atom_reply_t *reply = xcb_intern_atom_reply(connection, cookie, nullptr);
    if (reply == nullptr)
        return XCB_ATOM_NONE;
    const xcb_atom_t atom = reply->atom;
    std::free(reply);
    return atom;
}

std::vector<xcb_window_t> client_list(xcb_connection_t *connection, xcb_window_t root, xcb_atom_t atom)
{
    std::vector<xcb_window_t> windows;
    if (connection == nullptr || root == XCB_NONE || atom == XCB_ATOM_NONE)
        return windows;
    xcb_get_property_cookie_t cookie = xcb_get_property(connection, 0, root, atom, XCB_ATOM_WINDOW, 0, 1024);
    xcb_get_property_reply_t *reply = xcb_get_property_reply(connection, cookie, nullptr);
    if (reply == nullptr)
        return windows;
    const int length = xcb_get_property_value_length(reply);
    if (reply->format == 32 && length >= static_cast<int>(sizeof(xcb_window_t))) {
        const int count = length / static_cast<int>(sizeof(xcb_window_t));
        const auto *values = static_cast<const xcb_window_t *>(xcb_get_property_value(reply));
        windows.assign(values, values + count);
    }
    std::free(reply);
    return windows;
}

int window_pid(xcb_connection_t *connection, xcb_window_t window, xcb_atom_t atom)
{
    if (connection == nullptr || window == XCB_NONE || atom == XCB_ATOM_NONE)
        return 0;
    xcb_get_property_cookie_t cookie = xcb_get_property(connection, 0, window, atom, XCB_ATOM_CARDINAL, 0, 1);
    xcb_get_property_reply_t *reply = xcb_get_property_reply(connection, cookie, nullptr);
    if (reply == nullptr)
        return 0;
    int pid = 0;
    if (reply->format == 32 && xcb_get_property_value_length(reply) >= 4) {
        const auto *value = static_cast<const std::uint32_t *>(xcb_get_property_value(reply));
        if (value[0] > 0 && value[0] < 0x80000000u)
            pid = static_cast<int>(value[0]);
    }
    std::free(reply);
    return pid;
}

xcb_window_t disk_terminal_window(xcb_connection_t *connection, xcb_window_t root)
{
    if (connection == nullptr || root == XCB_NONE || xcb_connection_has_error(connection) != 0)
        return XCB_NONE;
    const std::vector<int> pids = disk_terminal_pids();
    if (pids.empty())
        return XCB_NONE;
    const xcb_atom_t list_atom = intern_atom(connection, "_NET_CLIENT_LIST");
    const xcb_atom_t pid_atom = intern_atom(connection, "_NET_WM_PID");
    if (list_atom == XCB_ATOM_NONE || pid_atom == XCB_ATOM_NONE)
        return XCB_NONE;
    for (xcb_window_t window : client_list(connection, root, list_atom)) {
        const int pid = window_pid(connection, window, pid_atom);
        if (pid <= 0)
            continue;
        for (int candidate : pids) {
            if (candidate == pid)
                return window;
        }
    }
    return XCB_NONE;
}

bool activate_window(xcb_connection_t *connection, xcb_window_t root, xcb_window_t window)
{
    if (connection == nullptr || root == XCB_NONE || window == XCB_NONE)
        return false;
    const xcb_atom_t atom = intern_atom(connection, "_NET_ACTIVE_WINDOW");
    if (atom == XCB_ATOM_NONE)
        return false;
    xcb_client_message_event_t event{};
    event.response_type = XCB_CLIENT_MESSAGE;
    event.format = 32;
    event.window = window;
    event.type = atom;
    event.data.data32[0] = 1;
    event.data.data32[1] = XCB_CURRENT_TIME;
    event.data.data32[2] = 0;
    xcb_send_event(connection, 0, root,
                   XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
                   reinterpret_cast<const char *>(&event));
    xcb_flush(connection);
    return true;
}

} // namespace

class CardPointerFilter : public QObject {
public:
    explicit CardPointerFilter(DockController *controller)
        : controller_(controller)
    {
    }

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (controller_ != nullptr && event != nullptr)
            controller_->take_pointer(watched, event);
        return false;
    }

private:
    DockController *controller_ = nullptr;
};

DockController::DockController(UpQuickBar *bar)
    : bar_(bar)
    , pulse_(new PulseVolume)
{
    hold_primary_lock();
    posts_ = new QObject;
    pointer_ = new CardPointerFilter(this);
    weather_ = weather_pending(0);
    zones_ = zones_pending(0);
    if (bar_ == nullptr)
        return;
    bar_->set_actions(this);
    surface_ = new UpQuickSurface(bar_);
    surface_->set_host(this);
    surface_->installEventFilter(pointer_);
}

DockController::~DockController()
{
    release_displays_sheet();
    close_menu();
    if (notify_ != nullptr) {
        notify_->kill();
        notify_ = nullptr;
    }
    ++epoch_;
    delete weather_client_;
    weather_client_ = nullptr;
    delete weather_timer_;
    weather_timer_ = nullptr;
    delete posts_;
    posts_ = nullptr;
    open_slot_.clear();
    for (const std::unique_ptr<JsRealm> &realm : realms_) {
        if (realm != nullptr)
            realm->destroy_card();
    }
    realms_.clear();
    if (surface_ != nullptr) {
        surface_->removeEventFilter(pointer_);
        surface_->set_host(nullptr);
        surface_->unmap_popup();
        surface_ = nullptr;
    }
    delete pointer_;
    pointer_ = nullptr;
    stop_timers();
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
    load_realms();
    apply();
    if (pulse_ != nullptr)
        pulse_->start();
    try_i3();
    start_timers();
    if (weather_fetch_)
        post([this]() { kick_weather(); });
    ensure_notify();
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
    refresh_screens();
    sample_bluetooth();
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
    facts.bluetooth_available = bluetooth_cache_.find("\"available\":true") != std::string::npos;
    facts.monitors_available = !screens_sampled_
        || screens_cache_.find("\"name\":") != std::string::npos;
    facts.weather_available = weather_.available;
    facts.weather_text = weather_.text;
    facts.screen = pin_;
    facts.desk_mode = desk_mode_from_screens(screens_cache_);
    facts.desk_editing = desk_editing_from_screens(screens_cache_);
    facts.desk_split = have_split_preview_ ? split_preview_ : desk_split_from_screens(screens_cache_);
    desk_names_from_screens(screens_cache_, facts.desk_names);
    const DeskPlace place = desk_place_for_screen(screens_cache_, pin_);
    facts.desk_base = place.base;
    facts.desk_count = place.count;
    desk_base_ = place.base;
    desk_count_ = place.count;
    const BarRow row = build_bar_row(facts, load_plugin_order());
    bar_->set_row(row);
    sync_desk_keyboard();
    if (surface_ != nullptr)
        surface_->set_theme(row.background, row.accent);
    deliver_mapped();
}

void DockController::sample_time()
{
    time_ = time_now(++time_seq_);
    sample_zones();
    actions_.reap();
    ensure_notify();
    publish();
}

void DockController::sample_zones()
{
    const std::vector<ZoneName> names = config_.zones_set ? config_.zones : default_zones();
    zones_ = zones_at(names, civil_from(time_), ++zones_seq_);
}

void DockController::arm_weather()
{
    weather_fetch_ = false;
    if (!config_.latitude_set || !config_.longitude_set
        || !weather_coordinates_ok(config_.latitude, config_.longitude)) {
        weather_ = weather_unavailable(++weather_seq_);
        return;
    }
    weather_ = weather_pending(++weather_seq_);
    if (weather_client_ == nullptr)
        weather_client_ = new WeatherClient;
    if (weather_timer_ == nullptr && posts_ != nullptr) {
        weather_timer_ = new QTimer(posts_);
        weather_timer_->setSingleShot(true);
        weather_timer_->setInterval(kWeatherIntervalMs);
        QObject::connect(weather_timer_, &QTimer::timeout, posts_, [this]() { kick_weather(); });
    }
    weather_fetch_ = true;
}

void DockController::kick_weather()
{
    if (!weather_fetch_ || weather_busy_ || weather_client_ == nullptr)
        return;
    if (!config_.latitude_set || !config_.longitude_set
        || !weather_coordinates_ok(config_.latitude, config_.longitude))
        return;
    weather_busy_ = true;
    const std::uint64_t epoch = epoch_;
    const double latitude = config_.latitude;
    const double longitude = config_.longitude;
    weather_client_->request(latitude, longitude, config_.weather_place, civil_from(time_),
                             [this, epoch](WeatherSnapshot snapshot) {
                                 if (epoch != epoch_)
                                     return;
                                 weather_done(std::move(snapshot));
                             });
}

void DockController::weather_done(WeatherSnapshot snapshot)
{
    weather_busy_ = false;
    snapshot.seq = ++weather_seq_;
    weather_ = std::move(snapshot);
    publish();
    if (weather_timer_ != nullptr)
        weather_timer_->start();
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

void DockController::hold_primary_lock()
{
    if (primary_held_)
        return;
    if (primary_lock_.acquire_primary()) {
        primary_held_ = true;
        if (timers_started_)
            sample_bluetooth();
    }
}

namespace {

std::string desk_up_dir()
{
    const char *xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg != nullptr && xdg[0] != '\0')
        return std::string(xdg) + "/up";
    const std::string home = passwd_home();
    if (home.empty())
        return {};
    return home + "/.config/up";
}

std::string desk_file(const char *name)
{
    const std::string dir = desk_up_dir();
    if (dir.empty() || name == nullptr)
        return {};
    std::ifstream in(dir + "/" + name);
    if (!in)
        return {};
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void ensure_dir(const std::string &dir)
{
    if (dir.empty())
        return;
    std::string path;
    for (char c : dir) {
        path.push_back(c);
        if (c == '/' && path.size() > 1)
            mkdir(path.c_str(), 0755);
    }
    mkdir(dir.c_str(), 0755);
}

// First line 1 while editing. Second line is the output that owns the keyboard.
// Removed on Escape.
void set_desk_editing(bool on, const std::string &owner)
{
    const std::string dir = desk_up_dir();
    if (dir.empty())
        return;
    const std::string path = dir + "/desk-editing";
    if (!on) {
        unlink(path.c_str());
        return;
    }
    ensure_dir(dir);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out)
        return;
    out << '1';
    if (!owner.empty() && owner.find('\n') == std::string::npos)
        out << '\n' << owner;
    out << '\n';
}

// Mode, split, names, editing, cells, a place rejection, and night light.
// A change to any of them refreshes the screens snapshot.
std::string saved_desk_stamp()
{
    static FileTextCache caches[7];
    static const char *const names[] = {"desk-mode", "desk-split", "desk-names", "desk-editing",
                                        "desk-cells", "desk-place-error", "night-light"};
    const std::string dir = desk_up_dir();
    std::string stamp;
    for (int i = 0; i < 7; ++i) {
        if (i != 0)
            stamp += "\n";
        if (!dir.empty())
            stamp += cached_file_text(dir + "/" + names[i], &caches[i], 0);
    }
    return stamp;
}

// Missing enabled counts as on. A pin that is not listed is off.
bool output_on_for_pin(const std::string &screens, const std::string &pin)
{
    if (pin.empty())
        return false;
    JsonValue root;
    if (!json_parse(screens, &root) || root.type != JsonValue::Type::Object)
        return false;
    const JsonValue *list = root.find("outputs");
    if (list == nullptr || list->type != JsonValue::Type::Array)
        return false;
    for (const JsonValue &item : list->array) {
        if (item.type != JsonValue::Type::Object)
            continue;
        const JsonValue *name = item.find("name");
        if (name == nullptr || name->type != JsonValue::Type::String || name->text != pin)
            continue;
        if (const JsonValue *field = item.find("enabled"))
            return field->as_bool(true);
        return true;
    }
    return false;
}

} // namespace

void DockController::poll_inputs()
{
    const std::string mode = saved_desk_stamp();
    if (!desk_mode_loaded_ || mode != desk_mode_text_) {
        desk_mode_loaded_ = true;
        desk_mode_text_ = mode;
        if (!split_dragging_)
            have_split_preview_ = false;
        refresh_screens();
        publish();
        if (open_slot_ == "monitors" || menu_slot_ == "monitors") {
            JsRealm *realm = realm_for_slot("monitors");
            if (realm != nullptr && realm->alive()) {
                realm->show_card();
                realm->draw_card();
            }
        }
    }
    // The other bar releases on its own poll. Retry here so this bar
    // takes the keyboard without waiting for the next one-second sample.
    sync_desk_keyboard();
    poll_signals();
    if (!primary_held_) {
        const std::string path = upquick_runtime_path("bluetooth");
        const std::string text = cached_file_text(path, &bluetooth_file_, 65536);
        if (!text.empty() && text != bluetooth_cache_) {
            bluetooth_cache_ = text;
            publish();
        }
    }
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
    if (open_slot_ == "monitors" || menu_slot_ == "monitors") {
        if (!displays_sheet_owned_ || !upquick_runtime_present("displays-sheet"))
            claim_displays_sheet();
    }
    sync_name_card();
}

void DockController::claim_displays_sheet()
{
    upquick_write_runtime("displays-sheet", "pid=" + std::to_string(static_cast<int>(getpid())) + "\n");
    displays_sheet_owned_ = true;
    sync_name_card();
}

void DockController::release_displays_sheet()
{
    if (!displays_sheet_owned_)
        return;
    upquick_clear_runtime("displays-sheet");
    displays_sheet_owned_ = false;
    sync_name_card();
}

void DockController::sync_name_card()
{
    if (bar_ == nullptr)
        return;
    std::string body;
    const bool present = upquick_peek_runtime("displays-sheet", &body);
    int owner = 0;
    if (present && body.compare(0, 4, "pid=") == 0)
        owner = std::atoi(body.c_str() + 4);
    const bool owner_alive = owner > 1 && kill(static_cast<pid_t>(owner), 0) == 0;
    const bool sheet_open = present && displays_sheet_open(body, owner_alive);
    const bool output_on = have_output_ && output_on_for_pin(screens_cache_, pin_);
    const bool show = displays_name_card(sheet_open, output_on) && !pin_.empty();
    bar_->set_name_card(show, pin_, x_, y_, width_, height_);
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
    every(30000, &DockController::sample_bluetooth);
    every(60000, &DockController::sample_disk);
    every(100, &DockController::poll_inputs);
    every(5000, &DockController::try_i3);
}

void DockController::run_command(const std::string &id)
{
    if (id == "system-menu" && !actions_.uses_replacement("system-menu")) {
        open_page("main");
        return;
    }
    // The storage item is one window. Focus it when it is already open.
    if (id == "disk-usage" && !actions_.uses_replacement("disk-usage")) {
        xcb_connection_t *connection = nullptr;
        if (qApp != nullptr) {
            auto *x11 = qApp->nativeInterface<QNativeInterface::QX11Application>();
            connection = x11 == nullptr ? nullptr : x11->connection();
        }
        const xcb_window_t root = connection == nullptr
            ? XCB_NONE
            : root_window(connection, screen_number_from_display(std::getenv("DISPLAY")));
        const std::string path = i3_socket_path(connection, root);
        if (i3_focus_instance(path, "up-disk"))
            return;
        const xcb_window_t window = disk_terminal_window(connection, root);
        if (window != XCB_NONE) {
            if (!i3_focus_x_window(path, static_cast<long long>(window)))
                activate_window(connection, root, window);
            return;
        }
    }
    actions_.run(id, passwd_home());
}

void DockController::sync_desk_keyboard()
{
    if (bar_ == nullptr)
        return;
    const std::string file = desk_file("desk-editing");
    if (file.find('1') == std::string::npos)
        return;
    const std::string owner = desk_edit_owner(file);
    if (!owner.empty() && owner != pin_)
        bar_->drop_desk_keyboard();
    else
        bar_->retry_desk_keyboard();
}

void DockController::begin_desk_edit()
{
    set_desk_editing(true, pin_);
    refresh_screens();
    desk_mode_loaded_ = true;
    desk_mode_text_ = saved_desk_stamp();
    publish();
}

void DockController::claim_desk_keyboard()
{
    const std::string file = desk_file("desk-editing");
    if (file.find('1') == std::string::npos)
        return;
    set_desk_editing(true, pin_);
    refresh_screens();
    desk_mode_loaded_ = true;
    desk_mode_text_ = saved_desk_stamp();
    publish();
    if (bar_ != nullptr)
        bar_->retry_desk_keyboard();
}

void DockController::end_desk_edit()
{
    set_desk_editing(false, {});
    split_dragging_ = false;
    have_split_preview_ = false;
    split_preview_.clear();
    refresh_screens();
    desk_mode_loaded_ = true;
    desk_mode_text_ = saved_desk_stamp();
    publish();
}

void DockController::rename_desk(int station, const std::string &text)
{
    const std::vector<std::string> argv = workspace_name_argv(station, text);
    if (argv.empty())
        return;
    actions_.spawn_argv(argv);
}

void DockController::preview_divider(int index, int left, bool commit)
{
    if (!split_dragging_) {
        split_base_ = have_split_preview_ ? split_preview_ : desk_split_from_screens(screens_cache_);
        split_dragging_ = true;
    }
    split_preview_ = shift_divider(split_base_, index, left);
    have_split_preview_ = true;
    publish();
    if (!commit)
        return;
    split_dragging_ = false;
    const std::vector<std::string> argv = workspace_split_argv(split_preview_);
    if (argv.empty() || !actions_.spawn_argv(argv)) {
        have_split_preview_ = false;
        split_preview_.clear();
        publish();
    }
}

void DockController::focus_workspace(const std::string &name, int index)
{
    if (actions_.show_workspace(pin_, index))
        return;
    i3_.focus(name);
}

void DockController::scroll_workspace(int direction)
{
    if (desk_editing_from_screens(screens_cache_))
        return;
    if (!i3_snapshot_.available)
        return;
    if (pin_.empty()) {
        const std::string name = workspace_scroll_name(i3_snapshot_.workspaces, direction);
        if (!name.empty())
            i3_.focus(name);
        return;
    }
    std::vector<I3Workspace> mine;
    if (desk_base_ >= 1 && desk_count_ >= 1 && desk_count_ <= 20) {
        for (int step = 0; step < desk_count_; ++step) {
            I3Workspace slot;
            slot.index = desk_base_ + step;
            slot.name = std::to_string(slot.index);
            slot.output = pin_;
            for (const I3Workspace &workspace : i3_snapshot_.workspaces) {
                if (workspace.index == slot.index && workspace.output == pin_) {
                    slot = workspace;
                    break;
                }
            }
            mine.push_back(slot);
        }
    } else {
        for (const I3Workspace &workspace : i3_snapshot_.workspaces) {
            if (workspace.output != pin_)
                continue;
            mine.push_back(workspace);
        }
    }
    const int index = workspace_scroll_index(mine, direction);
    if (index < 1)
        return;
    if (actions_.show_workspace(pin_, index))
        return;
    std::string name = std::to_string(index);
    for (const I3Workspace &workspace : mine) {
        if (workspace.index == index && !workspace.name.empty()) {
            name = workspace.name;
            break;
        }
    }
    i3_.focus(name);
}

void DockController::close_popup()
{
    const bool monitors = open_slot_ == "monitors";
    JsRealm *realm = open_slot_.empty() ? nullptr : realm_for_slot(open_slot_);
    if (realm != nullptr)
        realm->hide_card();
    if (surface_ != nullptr)
        surface_->close_popup();
    if (monitors && menu_slot_ != "monitors")
        release_displays_sheet();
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
    if (bar_ != nullptr)
        bar_->set_popup_module(mapped ? module_id : std::string());
    if (mapped || open_slot_.empty())
        return;
    JsRealm *realm = realm_for_slot(open_slot_);
    const bool monitors = open_slot_ == "monitors";
    open_slot_.clear();
    if (realm != nullptr)
        realm->destroy_card();
    if (monitors && menu_slot_ != "monitors")
        release_displays_sheet();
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
        sync_name_card();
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
    sync_name_card();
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
    if (relevant) {
        refresh_screens();
        apply();
        publish();
        if (open_slot_ == "monitors" || menu_slot_ == "monitors") {
            JsRealm *realm = realm_for_slot("monitors");
            if (realm != nullptr && realm->alive()) {
                realm->show_card();
                realm->draw_card();
            }
        }
    }
    return false;
}

JsRealm *DockController::realm_for_slot(const std::string &slot) const
{
    for (const std::unique_ptr<JsRealm> &realm : realms_) {
        if (realm != nullptr && realm->slot() == slot)
            return realm.get();
    }
    return nullptr;
}

bool DockController::slot_loaded(const std::string &id)
{
    const JsRealm *realm = realm_for_slot(id);
    return realm != nullptr && realm->alive();
}

std::string DockController::snapshot_json(const std::string &name) const
{
    if (name == "time")
        return time_json(time_);
    if (name == "battery")
        return battery_json(battery_);
    if (name == "cpu")
        return cpu_json(cpu_);
    if (name == "memory")
        return memory_json(memory_);
    if (name == "disk")
        return disk_json(disk_);
    if (name == "network")
        return network_json(network_);
    if (name == "volume")
        return volume_json(volume_);
    if (name == "i3")
        return i3_json(i3_snapshot_);
    if (name == "theme")
        return theme_json(theme_);
    if (name == "weather")
        return weather_json(weather_);
    if (name == "zones")
        return zones_json(zones_);
    if (name == "apps")
        return apps_cache_.empty() ? std::string("{\"apps\":[]}") : apps_cache_;
    if (name == "themes")
        return themes_cache_.empty() ? std::string("{\"themes\":[]}") : themes_cache_;
    if (name == "fonts")
        return fonts_json();
    if (name == "keys")
        return keys_cache_.empty() ? std::string("{\"keys\":[]}") : keys_cache_;
    if (name == "menu-page")
        return menu_page_json(menu_page_);
    if (name == "power")
        return power_state_json(passwd_home());
    if (name == "lock")
        return lock_state_json(passwd_home());
    if (name == "screens")
        return screens_cache_.empty() ? std::string("{\"outputs\":[]}") : screens_cache_;
    if (name == "bluetooth")
        return bluetooth_cache_.empty() ? std::string("{\"available\":false,\"powered\":false,\"devices\":[]}")
                                        : bluetooth_cache_;
    if (name == "notifications")
        return notifications_state_json(passwd_home());
    if (name == "clipboard")
        return clipboard_state_json(passwd_home());
    if (name == "ai")
        return ai_state_json(passwd_home());
    if (name == "bar-order") {
        JsonWriter writer;
        writer.begin_object();
        writer.key("order");
        writer.begin_array();
        for (const std::string &id : load_plugin_order())
            writer.string(id);
        writer.end_array();
        writer.end_object();
        return writer.str();
    }
    if (name == "pick")
        return pick_json(pick_title_, pick_rows_);
    return {};
}

void DockController::remember_seqs()
{
    seen_time_ = time_.seq;
    seen_battery_ = battery_.seq;
    seen_cpu_ = cpu_.seq;
    seen_memory_ = memory_.seq;
    seen_disk_ = disk_.seq;
    seen_network_ = network_.seq;
    seen_volume_ = volume_.seq;
    seen_i3_ = i3_snapshot_.seq;
    seen_theme_ = theme_.seq;
    seen_weather_ = weather_.seq;
    seen_zones_ = zones_.seq;
}

void DockController::post(std::function<void()> fn)
{
    if (posts_ == nullptr)
        return;
    const std::uint64_t epoch = epoch_;
    auto *timer = new QTimer(posts_);
    timer->setSingleShot(true);
    QObject::connect(timer, &QTimer::timeout, timer, [this, epoch, timer, fn = std::move(fn)]() {
        timer->deleteLater();
        if (epoch != epoch_ || posts_ == nullptr)
            return;
        fn();
    });
    timer->start(0);
}

void DockController::deliver_mapped()
{
    const bool mapped = surface_ != nullptr && surface_->popup_mapped() && !open_slot_.empty();
    JsRealm *realm = mapped ? realm_for_slot(open_slot_) : nullptr;
    if (realm == nullptr || !realm->alive()) {
        remember_seqs();
        return;
    }
    if (realm->in_hook()) {
        if (!deliver_queued_) {
            deliver_queued_ = true;
            post([this]() {
                deliver_queued_ = false;
                deliver_mapped();
            });
        }
        return;
    }
    struct Item {
        const char *name;
        std::uint64_t seq;
        std::uint64_t *seen;
    };
    const Item items[] = {
        {"time", time_.seq, &seen_time_},
        {"battery", battery_.seq, &seen_battery_},
        {"cpu", cpu_.seq, &seen_cpu_},
        {"memory", memory_.seq, &seen_memory_},
        {"disk", disk_.seq, &seen_disk_},
        {"network", network_.seq, &seen_network_},
        {"volume", volume_.seq, &seen_volume_},
        {"i3", i3_snapshot_.seq, &seen_i3_},
        {"theme", theme_.seq, &seen_theme_},
        {"weather", weather_.seq, &seen_weather_},
        {"zones", zones_.seq, &seen_zones_},
    };
    for (const Item &item : items) {
        if (item.seen == nullptr || item.seq == *item.seen)
            continue;
        const bool ok = realm->publish(item.name, snapshot_json(item.name));
        *item.seen = item.seq;
        if (!ok || !realm->alive())
            return;
    }
}

void DockController::run_internal(const std::string &id)
{
    if (pulse_ == nullptr)
        return;
    VolumeSink sink = pulse_->sink();
    if (!sink.present)
        return;
    int level = 0;
    if (volume_level_id(id, &level))
        volume_set(&sink, level);
    else if (id == "volume-up")
        volume_change(&sink, 5);
    else if (id == "volume-down")
        volume_change(&sink, -5);
    else if (id == "volume-toggle-mute")
        volume_toggle_mute(&sink);
    else
        return;
    const VolumeSink &current = pulse_->sink();
    if (current.present && current.percent == sink.percent && current.muted == sink.muted)
        return;
    pulse_->set_local(sink);
    pulse_->apply(sink);
    volume_ = volume_snapshot(sink, ++volume_seq_);
    pulse_generation_ = pulse_->generation();
    publish();
}

void DockController::load_realms()
{
    QImageReader::setAllocationLimit(1);
    LoaderEnv env;
    const char *data = std::getenv("UPQUICK_DATA");
    if (data != nullptr && data[0] != '\0')
        env.first_party_root = data;
    else
        env.first_party_root = "/usr/local/share/upquick/plugins";
    env.home = passwd_home();
    const char *config_home = std::getenv("XDG_CONFIG_HOME");
    std::string config_root;
    if (config_home != nullptr && config_home[0] != '\0')
        config_root = config_home;
    else if (!env.home.empty())
        config_root = env.home + "/.config";
    if (!config_root.empty()) {
        env.user_root = config_root + "/upquick/plugins";
        env.config_path = config_root + "/upquick/config.json";
        const ThemeFile theme_file = read_theme_file(env, config_root + "/upquick/theme.json");
        theme_ = theme_file.snapshot;
        if (theme_file.read == ThemeRead::Invalid)
            std::fprintf(stderr, "upquick: theme.json invalid\n");
        else if (theme_file.read == ThemeRead::Rejected)
            std::fprintf(stderr, "upquick: theme.json rejected\n");
    }
    const char *state = std::getenv("XDG_STATE_HOME");
    if (state != nullptr)
        env.xdg_state_home = state;
    const char *data_home = std::getenv("XDG_DATA_HOME");
    if (data_home != nullptr)
        env.xdg_data_home = data_home;
    const char *up_state = std::getenv("UP_STATE_DIR");
    if (up_state != nullptr)
        env.up_state_dir = up_state;

    LoadResult loaded = load_plugins(env);
    config_ = loaded.config;
    sample_zones();
    arm_weather();
    if (loaded.config.invalid)
        std::fprintf(stderr, "upquick: config.json invalid\n");
    for (const auto &action : loaded.config.actions)
        actions_.replace_argv(action.first, action.second);

    for (PluginProgram &program : loaded.plugins) {
        std::vector<JsAsset> assets;
        bool assets_ok = true;
        for (PluginAsset &asset : program.assets) {
            JsAsset decoded;
            decoded.name = asset.name;
            if (!decode_png_asset(asset.bytes, &decoded.width, &decoded.height, &decoded.rgba)) {
                assets_ok = false;
                asset.bytes.clear();
                break;
            }
            asset.bytes.clear();
            asset.bytes.shrink_to_fit();
            assets.push_back(std::move(decoded));
        }
        program.source.shrink_to_fit();
        if (!assets_ok) {
            program.source.clear();
            std::fprintf(stderr, "upquick: %s load error\n", program.id.c_str());
            continue;
        }
        auto realm = std::make_unique<JsRealm>(program.id, program.slot);
        const std::string slot = program.slot;
        const std::string filename = program.entry;
        realm->bind_actions(&actions_, env.home);
        realm->bind_internal([this](const std::string &id) { run_internal(id); });
        realm->bind_snapshot([this](const std::string &name) { return snapshot_json(name); });
        realm->bind_request([this](const std::string &action, const std::string &detail) {
            on_shell_request(action, detail);
        });
        realm->bind_grant([this, slot](double width, double height, bool live) {
            JsGrant grant;
            const bool menu_surface = slot == "menu" || tool_page_name(slot);
            if (menu_surface && !live) {
                int granted_w = static_cast<int>(width);
                int granted_h = static_cast<int>(height);
                bool clamped = false;
                if (granted_w < 48) {
                    granted_w = 48;
                    clamped = true;
                }
                if (granted_h < 48) {
                    granted_h = 48;
                    clamped = true;
                }
                if (granted_w > 480) {
                    granted_w = 480;
                    clamped = true;
                }
                if (granted_h > 320) {
                    granted_h = 320;
                    clamped = true;
                }
                grant.width = granted_w;
                grant.height = granted_h;
                grant.clamped = clamped;
                grant.scale = 1;
                return grant;
            }
            if (menu_surface && live) {
                if (menu_ == nullptr || menu_slot_ != slot || !menu_->mapped()) {
                    grant.closed = true;
                    return grant;
                }
                grant.width = menu_->width();
                grant.height = menu_->height();
                grant.scale = 1;
                return grant;
            }
            if (!live) {
                const ContentGrant content = clamp_content(width, height, width_, height_);
                if (content.range_error)
                    grant.range = true;
                else {
                    grant.width = content.width;
                    grant.height = content.height;
                    grant.clamped = content.clamped;
                    grant.scale = content.scale > 0 ? content.scale : 1;
                }
                return grant;
            }
            if (surface_ == nullptr || open_slot_ != slot) {
                grant.closed = true;
                return grant;
            }
            const SurfaceGrant surface = surface_->request_size(width, height);
            if (surface.result == SurfaceResult::Range)
                grant.range = true;
            else if (surface.result != SurfaceResult::Ok)
                grant.closed = true;
            else {
                grant.width = surface.width;
                grant.height = surface.height;
                grant.clamped = surface.clamped;
                grant.scale = surface.scale > 0 ? surface.scale : 1;
            }
            return grant;
        });
        realm->bind_close([this, slot]() {
            if (menu_slot_ == slot) {
                if (bar_ != nullptr)
                    QTimer::singleShot(0, static_cast<QObject *>(bar_), [this]() { close_menu(); });
                return;
            }
            if (open_slot_ == slot)
                close_popup();
        });
        realm->bind_schedule([this, slot]() {
            post([this, slot]() {
                JsRealm *scheduled = realm_for_slot(slot);
                if (scheduled != nullptr)
                    scheduled->pump();
            });
        });
        realm->bind_fonts([this](std::string *ui, std::string *icon, int *px) {
            if (ui != nullptr)
                *ui = theme_.font_family.empty() ? std::string(kThemeFont) : theme_.font_family;
            if (icon != nullptr)
                *icon = theme_.icon_font_family.empty() ? std::string(kThemeIconFont) : theme_.icon_font_family;
            if (px != nullptr)
                *px = theme_.font_size > 0 ? theme_.font_size : kThemeFontPx;
        });
        realm->bind_frame([this, slot](QImage image, bool replace, bool urgent) {
            if (menu_slot_ == slot && menu_ != nullptr) {
                menu_->set_frame(std::move(image), replace, urgent);
                return;
            }
            if (surface_ == nullptr || open_slot_ != slot)
                return;
            surface_->set_cached_frame(std::move(image), replace, urgent);
        });
        const JsStart status = realm->start(program.source, filename, std::move(assets));
        program.source.clear();
        program.source.shrink_to_fit();
        if ((status == JsStart::Ready || status == JsStart::HookError) && realm->alive())
            realms_.push_back(std::move(realm));
    }
    publish();
}

void DockController::activate_slot(const std::string &slot)
{
    JsRealm *realm = realm_for_slot(slot);
    if (realm == nullptr || !realm->alive() || surface_ == nullptr)
        return;
    const bool mapped = surface_->popup_mapped();
    if (mapped && open_slot_ == slot) {
        close_popup();
        return;
    }
    if (slot == "monitors" || slot == "more")
        refresh_screens();
    if (slot == "bluetooth" || slot == "more")
        refresh_bluetooth();
    if (mapped) {
        JsRealm *previous = open_slot_.empty() ? nullptr : realm_for_slot(open_slot_);
        open_slot_ = slot;
        if (previous != nullptr && previous != realm)
            previous->destroy_card();
        const JsRealm::CardOpen card = realm->begin_card();
        if (card.closed || !realm->alive()) {
            realm->destroy_card();
            open_slot_.clear();
            close_popup();
            if (menu_slot_ != "monitors")
                release_displays_sheet();
            return;
        }
        const SurfaceGrant grant = surface_->handoff_module(slot, card.width, card.height);
        if (grant.result != SurfaceResult::Ok) {
            realm->destroy_card();
            open_slot_.clear();
            close_popup();
            if (menu_slot_ != "monitors")
                release_displays_sheet();
            return;
        }
        realm->note_opened();
        realm->show_card();
        realm->draw_card();
        if (slot == "monitors")
            claim_displays_sheet();
        else if (menu_slot_ != "monitors")
            release_displays_sheet();
        return;
    }
    if (!open_slot_.empty()) {
        JsRealm *previous = realm_for_slot(open_slot_);
        open_slot_.clear();
        if (previous != nullptr)
            previous->destroy_card();
    }
    const JsRealm::CardOpen card = realm->begin_card();
    if (card.closed || !realm->alive()) {
        realm->destroy_card();
        if (menu_slot_ != "monitors")
            release_displays_sheet();
        return;
    }
    open_slot_ = slot;
    const SurfaceGrant grant = surface_->open_module(slot, card.width, card.height);
    if (grant.result != SurfaceResult::Ok) {
        realm->destroy_card();
        open_slot_.clear();
        if (menu_slot_ != "monitors")
            release_displays_sheet();
        return;
    }
    realm->note_opened();
    realm->show_card();
    realm->draw_card();
    if (slot == "monitors")
        claim_displays_sheet();
    else if (menu_slot_ != "monitors")
        release_displays_sheet();
}

void DockController::popup_settled(int content_width, int content_height)
{
    if (open_slot_.empty() || surface_ == nullptr || !surface_->popup_mapped())
        return;
    JsRealm *realm = realm_for_slot(open_slot_);
    if (realm == nullptr || !realm->alive())
        return;
    if (realm->in_hook()) {
        post([this, content_width, content_height]() { popup_settled(content_width, content_height); });
        return;
    }
    realm->settle_card(content_width, content_height);
}

void DockController::take_pointer(QObject *watched, QEvent *event)
{
    if (event == nullptr || surface_ == nullptr || !surface_->popup_mapped() || open_slot_.empty())
        return;
    JsRealm *realm = realm_for_slot(open_slot_);
    if (realm == nullptr || !realm->alive() || realm->in_hook())
        return;
    QWidget *widget = qobject_cast<QWidget *>(watched);
    if (widget == nullptr)
        widget = surface_;
    const int content_w = std::max(0, widget->width() - kChromeW);
    const int content_h = std::max(0, widget->height() - kChromeH);
    const auto inside = [content_w, content_h](const QPointF &point, double *x, double *y) {
        const double cx = point.x() - static_cast<double>(kChromeLeft);
        const double cy = point.y() - static_cast<double>(kChromeTop);
        if (cx < 0.0 || cy < 0.0 || cx >= static_cast<double>(content_w) || cy >= static_cast<double>(content_h))
            return false;
        if (x != nullptr)
            *x = cx;
        if (y != nullptr)
            *y = cy;
        return true;
    };
    if (event->type() == QEvent::MouseMove) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if ((mouse->buttons() & Qt::LeftButton) == 0)
            return;
        if (content_w <= 0 || content_h <= 0)
            return;
        double x = mouse->position().x() - static_cast<double>(kChromeLeft);
        double y = mouse->position().y() - static_cast<double>(kChromeTop);
        if (x < 0.0)
            x = 0.0;
        if (y < 0.0)
            y = 0.0;
        const double x_max = static_cast<double>(content_w - 1);
        const double y_max = static_cast<double>(content_h - 1);
        if (x > x_max)
            x = x_max;
        if (y > y_max)
            y = y_max;
        realm->pointer_card("move", "left", x, y, 0);
        return;
    }
    if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() != Qt::LeftButton)
            return;
        double x = 0;
        double y = 0;
        if (!inside(mouse->position(), &x, &y))
            return;
        const char *type = event->type() == QEvent::MouseButtonPress ? "down" : "up";
        realm->pointer_card(type, "left", x, y, 0);
        return;
    }
    if (event->type() != QEvent::Wheel)
        return;
    auto *wheel = static_cast<QWheelEvent *>(event);
    double x = 0;
    double y = 0;
    if (!inside(wheel->position(), &x, &y))
        return;
    int delta = 0;
    if (wheel->angleDelta().y() > 0)
        delta = 1;
    else if (wheel->angleDelta().y() < 0)
        delta = -1;
    else if (wheel->angleDelta().x() > 0)
        delta = 1;
    else if (wheel->angleDelta().x() < 0)
        delta = -1;
    realm->pointer_card("wheel", nullptr, x, y, delta);
}
