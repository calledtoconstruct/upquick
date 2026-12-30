#include "animate/geom.h"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <xcb/xcb.h>
#include <xcb/xtest.h>

namespace {

struct Card {
    const char *id;
    int content_w;
    int content_h;
};

// Rightmost painted module first. build_bar_row appends these left to right.
const Card kCards[] = {
    {"date", 280, 240},
    {"world-clock", 468, 276},
    {"weather", 336, 180},
    {"battery", 220, 120},
    {"volume", 420, 196},
};

constexpr int kCardCount = 5;
constexpr int kStepPx = 4;

struct Win {
    xcb_window_t id = XCB_NONE;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    bool viewable = false;
};

int fail(const char *text)
{
    std::fprintf(stderr, "upquick: xvfb five cards %s\n", text);
    return 1;
}

int fail_text(const std::string &text)
{
    std::fprintf(stderr, "upquick: xvfb five cards %s\n", text.c_str());
    return 1;
}

std::string read_all(const std::string &path)
{
    std::ifstream in(path);
    if (!in)
        return {};
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool allowed_log(const std::string &line)
{
    if (line.compare(0, 20, "upquick: map output=") == 0)
        return true;
    if (line.compare(0, 19, "upquick: popup map ") == 0)
        return true;
    return line == "upquick: popup unmap";
}

bool shell_log_error(const std::string &text, std::string *line)
{
    std::size_t cursor = 0;
    while (cursor < text.size()) {
        const std::size_t end = text.find('\n', cursor);
        std::string row = text.substr(cursor, end == std::string::npos ? std::string::npos : end - cursor);
        if (!row.empty() && row.back() == '\r')
            row.pop_back();
        if (row.compare(0, 9, "upquick: ") == 0 && !allowed_log(row)) {
            if (line != nullptr)
                *line = row;
            return true;
        }
        if (end == std::string::npos)
            break;
        cursor = end + 1;
    }
    return false;
}

bool mkdir_at(const std::string &path)
{
    if (mkdir(path.c_str(), 0700) == 0 || errno == EEXIST)
        return true;
    return false;
}

std::string real_path(const char *path)
{
    char *resolved = realpath(path, nullptr);
    if (resolved == nullptr)
        return {};
    std::string text(resolved);
    std::free(resolved);
    return text;
}

bool wait_exit(pid_t pid, int *status, int timeout_ms)
{
    const int slices = timeout_ms / 20;
    for (int index = 0; index < slices; ++index) {
        const pid_t got = waitpid(pid, status, WNOHANG);
        if (got == pid)
            return true;
        if (got < 0)
            return false;
        usleep(20 * 1000);
    }
    return false;
}

void stop_child(pid_t pid)
{
    if (pid <= 0)
        return;
    kill(pid, SIGTERM);
    int status = 0;
    if (!wait_exit(pid, &status, 1000)) {
        kill(pid, SIGKILL);
        waitpid(pid, &status, 0);
    }
}

bool child_alive(pid_t pid)
{
    int status = 0;
    const pid_t got = waitpid(pid, &status, WNOHANG);
    return got == 0;
}

std::string wm_class(xcb_connection_t *connection, xcb_window_t window)
{
    xcb_get_property_reply_t *reply = xcb_get_property_reply(
        connection,
        xcb_get_property(connection, 0, window, XCB_ATOM_WM_CLASS, XCB_ATOM_STRING, 0, 64),
        nullptr);
    if (reply == nullptr)
        return {};
    const int length = xcb_get_property_value_length(reply);
    const char *value = static_cast<const char *>(xcb_get_property_value(reply));
    std::string text(value, value + (length > 0 ? length : 0));
    std::free(reply);
    return text;
}

bool class_is(const std::string &wm, const char *expected, std::size_t bytes)
{
    return wm.size() >= bytes && std::memcmp(wm.data(), expected, bytes) == 0;
}

void collect(xcb_connection_t *connection, xcb_window_t window, std::vector<xcb_window_t> *out)
{
    xcb_query_tree_reply_t *reply = xcb_query_tree_reply(
        connection, xcb_query_tree(connection, window), nullptr);
    if (reply == nullptr)
        return;
    const int count = xcb_query_tree_children_length(reply);
    xcb_window_t *children = xcb_query_tree_children(reply);
    for (int index = 0; index < count; ++index) {
        out->push_back(children[index]);
        collect(connection, children[index], out);
    }
    std::free(reply);
}

bool window_box(xcb_connection_t *connection, xcb_window_t window, xcb_window_t root, Win *out)
{
    xcb_get_window_attributes_reply_t *attributes = xcb_get_window_attributes_reply(
        connection, xcb_get_window_attributes(connection, window), nullptr);
    if (attributes == nullptr)
        return false;
    const bool viewable = attributes->map_state == XCB_MAP_STATE_VIEWABLE;
    std::free(attributes);
    xcb_get_geometry_reply_t *geometry = xcb_get_geometry_reply(
        connection, xcb_get_geometry(connection, window), nullptr);
    xcb_translate_coordinates_reply_t *translated = xcb_translate_coordinates_reply(
        connection, xcb_translate_coordinates(connection, window, root, 0, 0), nullptr);
    if (geometry == nullptr || translated == nullptr) {
        std::free(geometry);
        std::free(translated);
        return false;
    }
    out->id = window;
    out->x = translated->dst_x;
    out->y = translated->dst_y;
    out->width = geometry->width;
    out->height = geometry->height;
    out->viewable = viewable;
    std::free(geometry);
    std::free(translated);
    return true;
}

bool find_class(xcb_connection_t *connection, xcb_window_t root, const char *expected,
                std::size_t bytes, bool viewable_only, Win *out)
{
    std::vector<xcb_window_t> windows;
    collect(connection, root, &windows);
    for (const xcb_window_t window : windows) {
        if (!class_is(wm_class(connection, window), expected, bytes))
            continue;
        Win box;
        if (!window_box(connection, window, root, &box))
            continue;
        if (viewable_only && !box.viewable)
            continue;
        *out = box;
        return true;
    }
    return false;
}

bool find_bar(xcb_connection_t *connection, xcb_window_t root, Win *out)
{
    const char expected[] = "upquick\0UpQuickBar";
    return find_class(connection, root, expected, sizeof expected - 1, true, out);
}

bool find_popup(xcb_connection_t *connection, xcb_window_t root, Win *out)
{
    const char expected[] = "upquick\0UpQuickSurface";
    return find_class(connection, root, expected, sizeof expected - 1, true, out);
}

template <typename Pred>
bool wait_until(int timeout_ms, Pred pred)
{
    const int slice = 20;
    for (int elapsed = 0; elapsed <= timeout_ms; elapsed += slice) {
        if (pred())
            return true;
        usleep(slice * 1000);
    }
    return false;
}

bool xtest_ready(xcb_connection_t *connection)
{
    const xcb_query_extension_reply_t *extension = xcb_get_extension_data(connection, &xcb_test_id);
    if (extension == nullptr || extension->present == 0)
        return false;
    xcb_test_get_version_reply_t *version = xcb_test_get_version_reply(
        connection, xcb_test_get_version(connection, XCB_TEST_MAJOR_VERSION, XCB_TEST_MINOR_VERSION),
        nullptr);
    if (version == nullptr)
        return false;
    std::free(version);
    return true;
}

bool fake_input(xcb_connection_t *connection, uint8_t type, uint8_t detail, xcb_window_t root,
                int x, int y)
{
    xcb_generic_error_t *error = xcb_request_check(
        connection,
        xcb_test_fake_input_checked(connection, type, detail, XCB_CURRENT_TIME, root,
                                    static_cast<int16_t>(x), static_cast<int16_t>(y), 0));
    if (error == nullptr)
        return true;
    std::free(error);
    return false;
}

bool click_at(xcb_connection_t *connection, xcb_window_t root, int x, int y)
{
    // This X server treats detail 0 as an absolute move. detail 1 adds rootX, rootY.
    if (!fake_input(connection, XCB_MOTION_NOTIFY, 0, root, x, y))
        return false;
    usleep(20 * 1000);
    if (!fake_input(connection, XCB_BUTTON_PRESS, 1, root, x, y))
        return false;
    usleep(20 * 1000);
    if (!fake_input(connection, XCB_BUTTON_RELEASE, 1, root, x, y))
        return false;
    usleep(20 * 1000);
    return true;
}

int card_for_width(int width)
{
    for (int index = 0; index < kCardCount; ++index) {
        const Outer outer = outer_for_content(kCards[index].content_w, kCards[index].content_h);
        if (outer.width == width)
            return index;
    }
    return -1;
}

int expected_height(int index)
{
    return outer_for_content(kCards[index].content_w, kCards[index].content_h).height;
}

bool write_config(const std::string &path, const char *noop, std::string *why)
{
    const std::string body = std::string("{\"actions\":{\"system-menu\":[\"") + noop
        + "\"],\"system-monitor\":[\"" + noop + "\"],\"disk-usage\":[\"" + noop
        + "\"],\"wifi\":[\"" + noop + "\"]}}\n";
    FILE *file = std::fopen(path.c_str(), "w");
    if (file == nullptr) {
        if (why != nullptr)
            *why = std::strerror(errno);
        return false;
    }
    const std::size_t wrote = std::fwrite(body.data(), 1, body.size(), file);
    const int closed = std::fclose(file);
    if (wrote == body.size() && closed == 0)
        return true;
    if (why != nullptr)
        *why = std::strerror(errno);
    return false;
}

const char *noop_argv()
{
    if (access("/usr/bin/true", X_OK) == 0)
        return "/usr/bin/true";
    if (access("/bin/true", X_OK) == 0)
        return "/bin/true";
    return nullptr;
}

} // namespace

int five_cards_main(int argc, char **argv)
{
    if (argc != 4) {
        std::fprintf(stderr,
                     "upquick: xvfb check usage: xvfb_check --cards /path/to/upquick /path/to/plugins\n");
        return 2;
    }

    const std::string binary = real_path(argv[2]);
    const std::string plugins = real_path(argv[3]);
    if (binary.empty() || plugins.empty())
        return fail("binary or plugins path");
    const char *manifests[] = {"calendar", "volume", "weather", "world-clock", "battery"};
    for (const char *id : manifests) {
        const std::string manifest = plugins + "/" + id + "/upquick.json";
        if (access(manifest.c_str(), R_OK) != 0)
            return fail_text(std::string("missing ") + manifest);
    }

    char temp_template[] = "/tmp/upquick-five-cards-XXXXXX";
    if (mkdtemp(temp_template) == nullptr)
        return fail("temp dir");
    const std::string home(temp_template);
    const std::string config_home = home + "/config";
    const std::string runtime = home + "/runtime";
    const std::string state = home + "/state";
    const std::string data = home + "/data";
    const std::string up_state = home + "/up-state";
    const std::string config_dir = config_home + "/upquick";
    const std::string config_path = config_dir + "/config.json";
    const std::string log_path = home + "/stderr.txt";
    if (!mkdir_at(config_home) || !mkdir_at(config_dir) || !mkdir_at(runtime) || !mkdir_at(state)
        || !mkdir_at(data) || !mkdir_at(up_state))
        return fail("temp dirs");
    const char *noop = noop_argv();
    std::string config_why;
    if (noop == nullptr || !write_config(config_path, noop, &config_why))
        return fail_text(std::string("config.json ") + config_why);

    const pid_t child = fork();
    if (child < 0)
        return fail("fork");
    if (child == 0) {
        setenv("UPQUICK_DATA", plugins.c_str(), 1);
        setenv("XDG_CONFIG_HOME", config_home.c_str(), 1);
        setenv("XDG_RUNTIME_DIR", runtime.c_str(), 1);
        setenv("XDG_STATE_HOME", state.c_str(), 1);
        setenv("XDG_DATA_HOME", data.c_str(), 1);
        setenv("UP_STATE_DIR", up_state.c_str(), 1);
        unsetenv("MONITOR");
        const int log_fd = open(log_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (log_fd >= 0) {
            dup2(log_fd, STDERR_FILENO);
            close(log_fd);
        }
        execl(binary.c_str(), binary.c_str(), static_cast<char *>(nullptr));
        _exit(127);
    }

    int screen = 0;
    xcb_connection_t *connection = xcb_connect(nullptr, &screen);
    if (connection == nullptr || xcb_connection_has_error(connection) != 0) {
        stop_child(child);
        if (connection != nullptr)
            xcb_disconnect(connection);
        return fail("connect");
    }
    const xcb_setup_t *setup = xcb_get_setup(connection);
    xcb_screen_iterator_t iterator = xcb_setup_roots_iterator(setup);
    for (int index = 0; index < screen && iterator.rem > 0; ++index)
        xcb_screen_next(&iterator);
    if (iterator.data == nullptr) {
        stop_child(child);
        xcb_disconnect(connection);
        return fail("screen");
    }
    const xcb_window_t root = iterator.data->root;

    auto finish = [&](int code) {
        stop_child(child);
        xcb_disconnect(connection);
        return code;
    };

    if (!xtest_ready(connection))
        return finish(fail("XTEST extension is missing"));

    Win bar;
    const bool mapped = wait_until(3000, [&]() { return find_bar(connection, root, &bar); });
    if (!mapped)
        return finish(fail_text("dock was not mapped. " + read_all(log_path)));

    std::string early;
    if (shell_log_error(read_all(log_path), &early))
        return finish(fail_text(early));

    int next = 0;
    int x = bar.x + bar.width - 2;
    const int y = bar.y + bar.height / 2;
    const int left = bar.x + 1;
    while (next < kCardCount && x > left) {
        if (!child_alive(child))
            return finish(fail_text("upquick exited. " + read_all(log_path)));
        if (!click_at(connection, root, x, y))
            return finish(fail("click"));
        Win popup;
        const bool opened = wait_until(300, [&]() { return find_popup(connection, root, &popup); });
        if (!opened) {
            x -= kStepPx;
            continue;
        }
        const int index = card_for_width(popup.width);
        if (index < 0) {
            // Missing hardware is tucked under the more chip, which sits to the
            // right of the date card. That flyout is 480 content pixels wide.
            if (!click_at(connection, root, x, y))
                return finish(fail("click"));
            const bool closed = wait_until(500, [&]() { return !find_popup(connection, root, &popup); });
            if (!closed)
                return finish(fail("a non-card popup did not unmap"));
            x -= kStepPx;
            continue;
        }
        if (index > next) {
            // Battery and volume chips are omitted when that hardware is absent.
            next = index;
        }
        if (index < next) {
            if (index != next - 1)
                return finish(fail_text(std::string("opened ") + kCards[index].id + " out of order"));
            if (!click_at(connection, root, x, y))
                return finish(fail("click"));
            const bool closed = wait_until(500, [&]() { return !find_popup(connection, root, &popup); });
            if (!closed)
                return finish(fail_text(std::string(kCards[index].id) + " did not unmap"));
            x -= kStepPx;
            continue;
        }
        const int height = expected_height(index);
        const bool settled = wait_until(500, [&]() {
            Win box;
            return find_popup(connection, root, &box) && box.height == height && box.width == popup.width;
        });
        if (!settled)
            return finish(fail_text(std::string(kCards[index].id) + " did not reach height " + std::to_string(height)));
        std::string thrown;
        if (shell_log_error(read_all(log_path), &thrown))
            return finish(fail_text(thrown));
        if (!click_at(connection, root, x, y))
            return finish(fail("click"));
        const bool closed = wait_until(500, [&]() { return !find_popup(connection, root, &popup); });
        if (!closed)
            return finish(fail_text(std::string(kCards[index].id) + " did not unmap"));
        if (shell_log_error(read_all(log_path), &thrown))
            return finish(fail_text(thrown));
        ++next;
        x -= kStepPx;
    }
    if (next < 3)
        return finish(fail_text(std::string("did not open ") + kCards[next].id));

    std::string thrown;
    if (shell_log_error(read_all(log_path), &thrown))
        return finish(fail_text(thrown));

    const int code = finish(0);
    std::printf("upquick: xvfb five cards ok\n");
    return code;
}
