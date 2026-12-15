// Not part of the build run. Refuses the session DISPLAY before any X call.

#include "bar/placement.h"
#include "bar/strut.h"
#include "x11/outputs.h"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <string>
#include <vector>

#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <xcb/xcb.h>

namespace {

std::string display_key(const std::string &display)
{
    const std::size_t colon = display.rfind(':');
    if (colon == std::string::npos)
        return display;
    const std::string spec = display.substr(colon + 1);
    const std::size_t dot = spec.find('.');
    const std::string number = spec.substr(0, dot);
    const std::string screen = dot == std::string::npos ? "0" : spec.substr(dot + 1);
    if (number.empty())
        return display;
    return number + "." + (screen.empty() ? "0" : screen);
}

std::string environ_value(const std::string &path, const char *key)
{
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return {};
    std::string data;
    char buffer[4096];
    ssize_t count = 0;
    while ((count = read(fd, buffer, sizeof buffer)) > 0) {
        data.append(buffer, static_cast<std::size_t>(count));
        if (data.size() > 65536)
            break;
    }
    close(fd);
    const std::string needle = std::string(key) + "=";
    std::size_t cursor = 0;
    while (cursor < data.size()) {
        const std::size_t end = data.find('\0', cursor);
        const std::string entry = data.substr(
            cursor, end == std::string::npos ? std::string::npos : end - cursor);
        if (entry.compare(0, needle.size(), needle) == 0)
            return entry.substr(needle.size());
        if (end == std::string::npos)
            break;
        cursor = end + 1;
    }
    return {};
}

bool same_user(const std::string &proc_dir)
{
    struct stat st;
    if (stat(proc_dir.c_str(), &st) != 0)
        return false;
    return st.st_uid == getuid();
}

void add_session_display(std::vector<std::string> *displays, const std::string &value)
{
    if (!value.empty())
        displays->push_back(value);
}

std::vector<std::string> session_displays()
{
    std::vector<std::string> displays;
    if (const char *forced = std::getenv("UPQUICK_SESSION_DISPLAY"))
        add_session_display(&displays, forced);

    // The desktop session, not the parent shell: a reviewer points the shell
    // at Xvfb while i3 is still on the session display.
    DIR *directory = opendir("/proc");
    if (directory == nullptr)
        return displays;
    const char *names[] = {"i3", "Xorg", "X", "picom", "Xwayland", "Hyprland"};
    while (dirent *entry = readdir(directory)) {
        if (entry->d_name[0] < '1' || entry->d_name[0] > '9')
            continue;
        const std::string proc = std::string("/proc/") + entry->d_name;
        if (!same_user(proc))
            continue;
        std::ifstream comm(proc + "/comm");
        std::string name;
        std::getline(comm, name);
        bool wanted = false;
        for (const char *candidate : names) {
            if (name == candidate)
                wanted = true;
        }
        if (!wanted)
            continue;
        add_session_display(&displays, environ_value(proc + "/environ", "DISPLAY"));
    }
    closedir(directory);
    return displays;
}

// Refuse the desktop display. An empty process list is not proof of a private
// server: CI has none of these names. UPQUICK_ALLOW_HEADLESS=1 is the bypass
// for a display that is not one of those session processes.
enum class DisplayGate { Allow, Refuse };

DisplayGate display_gate(const char *display, bool allow_unknown)
{
    if (display == nullptr || display[0] == '\0')
        return DisplayGate::Refuse;
    const std::vector<std::string> sessions = session_displays();
    if (sessions.empty())
        return allow_unknown ? DisplayGate::Allow : DisplayGate::Refuse;
    const std::string mine = display_key(display);
    for (const std::string &session : sessions) {
        if (display_key(session) == mine)
            return DisplayGate::Refuse;
    }
    return DisplayGate::Allow;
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
    std::string text(value, value + length);
    std::free(reply);
    return text;
}

bool class_is_bar(const std::string &wm)
{
    const char expected[] = "upquick\0UpQuickBar";
    return wm.size() >= sizeof(expected) - 1
        && std::memcmp(wm.data(), expected, sizeof(expected) - 1) == 0;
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

int32_t card_as_int(uint32_t value)
{
    return static_cast<int32_t>(value);
}

bool property_cards(xcb_connection_t *connection, xcb_window_t window, xcb_atom_t atom,
                    std::vector<uint32_t> *values)
{
    xcb_get_property_reply_t *reply = xcb_get_property_reply(
        connection,
        xcb_get_property(connection, 0, window, atom, XCB_ATOM_CARDINAL, 0, 16), nullptr);
    if (reply == nullptr)
        return false;
    const int length = xcb_get_property_value_length(reply) / static_cast<int>(sizeof(uint32_t));
    auto *data = static_cast<uint32_t *>(xcb_get_property_value(reply));
    values->assign(data, data + length);
    const bool ok = reply->type == XCB_ATOM_CARDINAL;
    std::free(reply);
    return ok;
}

xcb_atom_t intern(xcb_connection_t *connection, const char *name)
{
    xcb_intern_atom_reply_t *reply = xcb_intern_atom_reply(
        connection,
        xcb_intern_atom(connection, 0, static_cast<uint16_t>(std::strlen(name)), name), nullptr);
    if (reply == nullptr)
        return XCB_ATOM_NONE;
    const xcb_atom_t atom = reply->atom;
    std::free(reply);
    return atom;
}

int fail(const char *text)
{
    std::fprintf(stderr, "upquick: xvfb check %s\n", text);
    return 1;
}

bool wait_exit(pid_t pid, int *status, int timeout_ms)
{
    const int slices = timeout_ms / 50;
    for (int index = 0; index < slices; ++index) {
        const pid_t got = waitpid(pid, status, WNOHANG);
        if (got == pid)
            return true;
        if (got < 0)
            return false;
        usleep(50 * 1000);
    }
    return false;
}

} // namespace

int five_cards_main(int argc, char **argv);

namespace {

bool headless_allowed()
{
    const char *flag = std::getenv("UPQUICK_ALLOW_HEADLESS");
    return flag != nullptr && std::strcmp(flag, "1") == 0;
}

} // namespace

int main(int argc, char **argv)
{
    if (display_gate(std::getenv("DISPLAY"), headless_allowed()) == DisplayGate::Refuse) {
        std::fprintf(stderr, "upquick: refusing to run on the session DISPLAY\n");
        return 2;
    }
    if (argc >= 2 && std::strcmp(argv[1], "--cards") == 0)
        return five_cards_main(argc, argv);
    if (argc < 2) {
        std::fprintf(stderr, "upquick: xvfb check usage: xvfb_check /path/to/upquick\n");
        return 2;
    }

    const pid_t child = fork();
    if (child < 0)
        return fail("fork");
    if (child == 0) {
        execl(argv[1], argv[1], static_cast<char *>(nullptr));
        _exit(127);
    }

    int screen = 0;
    xcb_connection_t *connection = xcb_connect(nullptr, &screen);
    if (connection == nullptr || xcb_connection_has_error(connection) != 0) {
        kill(child, SIGTERM);
        waitpid(child, nullptr, 0);
        if (connection != nullptr)
            xcb_disconnect(connection);
        return fail("connect");
    }

    const xcb_window_t root = root_window(connection, screen);
    const std::vector<Output> outputs = randr_outputs(connection, root);
    const char *monitor = std::getenv("MONITOR");
    const std::string pin = monitor == nullptr ? std::string() : std::string(monitor);
    // The pin step's xrandr query is inside the child. Here the name is the
    // env value when set, otherwise the UpQuick fallback on this server.
    const std::optional<Output> selected = select_output(pin, outputs);

    const xcb_atom_t type_atom = intern(connection, "_NET_WM_WINDOW_TYPE");
    const xcb_atom_t dock_atom = intern(connection, "_NET_WM_WINDOW_TYPE_DOCK");
    const xcb_atom_t strut_atom = intern(connection, "_NET_WM_STRUT_PARTIAL");

    xcb_window_t found = XCB_NONE;
    const int slices = 25;
    for (int slice = 0; slice < slices && found == XCB_NONE; ++slice) {
        std::vector<xcb_window_t> windows;
        collect(connection, root, &windows);
        for (const xcb_window_t window : windows) {
            if (class_is_bar(wm_class(connection, window))) {
                found = window;
                break;
            }
        }
        if (found == XCB_NONE)
            usleep(20 * 1000);
    }

    int status = 0;
    if (!selected || selected->width <= 0) {
        if (found != XCB_NONE) {
            kill(child, SIGTERM);
            waitpid(child, nullptr, 0);
            xcb_disconnect(connection);
            return fail("mapped with no connected output");
        }
        if (waitpid(child, &status, WNOHANG) == child) {
            xcb_disconnect(connection);
            return fail("exited while waiting for an output");
        }
    } else {
        if (found == XCB_NONE) {
            kill(child, SIGTERM);
            waitpid(child, nullptr, 0);
            xcb_disconnect(connection);
            return fail("dock was not mapped");
        }
        xcb_get_window_attributes_reply_t *attributes = xcb_get_window_attributes_reply(
            connection, xcb_get_window_attributes(connection, found), nullptr);
        if (attributes == nullptr || attributes->override_redirect != 0
            || attributes->map_state != XCB_MAP_STATE_VIEWABLE) {
            std::free(attributes);
            kill(child, SIGTERM);
            waitpid(child, nullptr, 0);
            xcb_disconnect(connection);
            return fail("override_redirect or map state");
        }
        std::free(attributes);

        xcb_translate_coordinates_reply_t *translated = xcb_translate_coordinates_reply(
            connection, xcb_translate_coordinates(connection, found, root, 0, 0), nullptr);
        xcb_get_geometry_reply_t *geometry = xcb_get_geometry_reply(
            connection, xcb_get_geometry(connection, found), nullptr);
        const DockGeometry expected = dock_geometry(selected->x, selected->y, selected->width);
        if (translated == nullptr || geometry == nullptr || translated->dst_x != expected.x
            || translated->dst_y != expected.y || geometry->width != expected.width
            || geometry->height != expected.height) {
            std::free(translated);
            std::free(geometry);
            kill(child, SIGTERM);
            waitpid(child, nullptr, 0);
            xcb_disconnect(connection);
            return fail("geometry");
        }
        std::free(translated);
        std::free(geometry);

        xcb_get_property_reply_t *types = xcb_get_property_reply(
            connection,
            xcb_get_property(connection, 0, found, type_atom, XCB_ATOM_ATOM, 0, 8), nullptr);
        bool saw_dock = false;
        if (types != nullptr) {
            const int count = xcb_get_property_value_length(types) / static_cast<int>(sizeof(xcb_atom_t));
            auto *atoms = static_cast<xcb_atom_t *>(xcb_get_property_value(types));
            for (int index = 0; index < count; ++index) {
                if (atoms[index] == dock_atom)
                    saw_dock = true;
            }
        }
        std::free(types);
        if (!saw_dock) {
            kill(child, SIGTERM);
            waitpid(child, nullptr, 0);
            xcb_disconnect(connection);
            return fail("dock atom");
        }

        std::vector<uint32_t> partial;
        const StrutPartial strut = strut_partial(selected->x, selected->y, selected->width);
        if (!property_cards(connection, found, strut_atom, &partial) || partial.size() != 12
            || card_as_int(partial[2]) != strut.top || card_as_int(partial[8]) != strut.top_start_x
            || card_as_int(partial[9]) != strut.top_end_x || partial[0] != 0 || partial[1] != 0
            || partial[3] != 0) {
            kill(child, SIGTERM);
            waitpid(child, nullptr, 0);
            xcb_disconnect(connection);
            return fail("strut");
        }

        std::vector<xcb_window_t> windows;
        collect(connection, root, &windows);
        int bars = 0;
        for (const xcb_window_t window : windows) {
            if (class_is_bar(wm_class(connection, window)))
                ++bars;
        }
        if (bars != 1) {
            kill(child, SIGTERM);
            waitpid(child, nullptr, 0);
            xcb_disconnect(connection);
            return fail("second output has a bar");
        }

        const pid_t second = fork();
        if (second < 0) {
            kill(child, SIGTERM);
            waitpid(child, nullptr, 0);
            xcb_disconnect(connection);
            return fail("fork");
        }
        if (second == 0) {
            execl(argv[1], argv[1], static_cast<char *>(nullptr));
            _exit(127);
        }
        int second_status = 0;
        const bool reaped = wait_exit(second, &second_status, 3000);
        if (!reaped) {
            kill(second, SIGKILL);
            waitpid(second, &second_status, 0);
        }
        if (!reaped || second_status == 0) {
            kill(child, SIGTERM);
            waitpid(child, nullptr, 0);
            xcb_disconnect(connection);
            return fail("second process did not refuse the lock");
        }
    }

    kill(child, SIGTERM);
    waitpid(child, &status, 0);
    xcb_disconnect(connection);
    std::printf("upquick: xvfb check ok\n");
    return 0;
}
