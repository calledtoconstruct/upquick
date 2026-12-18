#include "bar/pin_query.h"
#include "bar/placement.h"
#include "bar/strut.h"
#include "lock.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>

namespace {

int g_failures = 0;

void fail(int line, const char *text)
{
    std::fprintf(stderr, "fail strut_test.cc:%d: %s\n", line, text);
    ++g_failures;
}

void expect(bool condition, const char *text, int line)
{
    if (!condition)
        fail(line, text);
}

void expect_int(int actual, int wanted, const char *text, int line)
{
    if (actual == wanted)
        return;
    std::fprintf(stderr, "fail strut_test.cc:%d: %s actual=%d wanted=%d\n", line, text, actual,
                 wanted);
    ++g_failures;
}

void expect_str(const std::string &actual, const std::string &wanted, const char *text, int line)
{
    if (actual == wanted)
        return;
    std::fprintf(stderr, "fail strut_test.cc:%d: %s actual=\"%s\" wanted=\"%s\"\n", line, text,
                 actual.c_str(), wanted.c_str());
    ++g_failures;
}

void expect_strut(int output_x, int output_y, int output_width)
{
    const DockGeometry dock = dock_geometry(output_x, output_y, output_width);
    const StrutPartial strut = strut_partial(output_x, output_y, output_width);
    expect_int(dock.x, output_x, "dock x", __LINE__);
    expect_int(dock.y, output_y, "dock y", __LINE__);
    expect_int(dock.width, output_width, "dock width", __LINE__);
    expect_int(dock.height, 32, "dock height", __LINE__);
    expect_int(strut.top, output_y + 32, "strut top", __LINE__);
    expect_int(strut.top_start_x, output_x, "top_start_x", __LINE__);
    expect_int(strut.top_end_x, output_x + output_width - 1, "top_end_x", __LINE__);
    expect_int(strut.left, 0, "left", __LINE__);
    expect_int(strut.right, 0, "right", __LINE__);
    expect_int(strut.bottom, 0, "bottom", __LINE__);
    expect_int(strut.left_start_y, 0, "left_start_y", __LINE__);
    expect_int(strut.left_end_y, 0, "left_end_y", __LINE__);
    expect_int(strut.right_start_y, 0, "right_start_y", __LINE__);
    expect_int(strut.right_end_y, 0, "right_end_y", __LINE__);
    expect_int(strut.bottom_start_x, 0, "bottom_start_x", __LINE__);
    expect_int(strut.bottom_end_x, 0, "bottom_end_x", __LINE__);
    expect(strut_is_one_edge(strut), "constructed strut is one edge", __LINE__);
}

Output out(const char *name, int x, int y, int width, int height, bool connected, bool primary)
{
    Output output;
    output.name = name;
    output.x = x;
    output.y = y;
    output.width = width;
    output.height = height;
    output.connected = connected;
    output.primary = primary;
    return output;
}

void check_strut()
{
    expect_int(kBarHeightPx, 32, "24 pt at 96 DPI", __LINE__);
    expect_strut(1920, 0, 1280);
    expect_strut(0, 200, 1920);
    expect_strut(0, -80, 1024);
    expect_strut(100, -16, 800);

    StrutPartial both;
    both.top = 32;
    both.bottom = 32;
    expect(!strut_is_one_edge(both), "top and bottom together is rejected", __LINE__);
}

void check_pin()
{
    const char *one =
        "Screen 0: minimum 320 x 200, current 1366 x 768\n"
        "HDMI-1 disconnected primary (normal left inverted right x axis y axis)\n"
        "eDP-1 connected 1366x768+0+0 (normal left inverted right x axis y axis) 300mm x 170mm\n";
    expect_str(monitor_pin("", true, one), "eDP-1", "one connected output", __LINE__);
    expect_str(monitor_pin("", false, one), "", "xrandr missing leaves the pin empty", __LINE__);
    expect_str(monitor_pin("HDMI-2", true, one), "HDMI-2", "non-empty MONITOR is kept", __LINE__);
    expect_str(monitor_pin("HDMI-2", true, ""), "HDMI-2", "disconnected name is still the pin",
               __LINE__);

    const char *two =
        "eDP-1 connected primary 1920x1080+0+0\n"
        "HDMI-1 connected 1920x1080+1920+0\n";
    expect_str(monitor_pin("", true, two), "", "two outputs do not read the primary", __LINE__);
    expect_str(monitor_pin("", true, ""), "", "failed query leaves the pin empty", __LINE__);
    expect_str(monitor_pin("", true, "HDMI-1 disconnected\n"), "", "none connected", __LINE__);
}

void check_select()
{
    const Output primary = out("eDP-1", 0, 0, 1920, 1080, true, true);
    const Output second = out("HDMI-1", 1920, 0, 1280, 1024, true, false);
    const auto empty_pin = select_output("", {second, primary});
    expect(empty_pin.has_value(), "empty pin selects one output", __LINE__);
    expect_str(empty_pin->name, "eDP-1", "empty pin uses the connected primary", __LINE__);

    const auto pinned = select_output("HDMI-1", {primary, second});
    expect(pinned.has_value(), "pin selects", __LINE__);
    expect_str(pinned->name, "HDMI-1", "connected pin beats the primary", __LINE__);

    const Output dead_primary = out("eDP-1", 0, 0, 1920, 1080, false, true);
    const Output at_200 = out("HDMI-1", 0, 200, 800, 600, true, false);
    const Output later = out("DP-1", 800, 200, 800, 600, true, false);
    const auto fallback = select_output("eDP-1", {dead_primary, at_200, later});
    expect(fallback.has_value(), "disconnected pin falls back", __LINE__);
    expect_str(fallback->name, "HDMI-1", "first connected in RandR order", __LINE__);
    const DockGeometry moved = dock_geometry(fallback->x, fallback->y, fallback->width);
    const StrutPartial moved_strut = strut_partial(fallback->x, fallback->y, fallback->width);
    expect_int(moved.x, 0, "fallback x", __LINE__);
    expect_int(moved.y, 200, "fallback y", __LINE__);
    expect_int(moved_strut.top, 232, "fallback top", __LINE__);

    const Output origin = out("eDP-1", 0, 0, 1920, 1080, true, true);
    const Output shifted = out("eDP-1", 0, 200, 1600, 900, true, true);
    const auto before = select_output("eDP-1", {origin});
    const auto after = select_output("eDP-1", {shifted});
    expect_int(dock_geometry(before->x, before->y, before->width).y, 0, "before move", __LINE__);
    expect_int(dock_geometry(after->x, after->y, after->width).y, 200, "after move", __LINE__);
    expect_int(dock_geometry(after->x, after->y, after->width).width, 1600, "after resize",
               __LINE__);
    expect_int(strut_partial(after->x, after->y, after->width).top, 232, "strut follows y",
               __LINE__);

    const Output negative = out("HDMI-1", 1920, -40, 800, 600, true, false);
    const auto negative_pin = select_output("", {dead_primary, negative});
    expect_str(negative_pin->name, "HDMI-1", "negative output is selectable", __LINE__);
    expect_int(dock_geometry(negative_pin->x, negative_pin->y, negative_pin->width).y, -40,
               "negative dock y", __LINE__);
    expect_int(strut_partial(negative_pin->x, negative_pin->y, negative_pin->width).top, -8,
               "negative strut top", __LINE__);

    expect(!select_output("", {dead_primary}).has_value(), "no connected output", __LINE__);
    expect(!select_output("eDP-1", {dead_primary}).has_value(), "pinned output is gone", __LINE__);
}

void check_lock_path()
{
    expect_str(upquick_lock_path("/run/user/1000", true, 1000),
               "/run/user/1000/upquick-1000.lock", "runtime dir", __LINE__);
    expect_str(upquick_lock_path("/run/user/1000/", true, 1000),
               "/run/user/1000/upquick-1000.lock", "trailing slash", __LINE__);
    expect_str(upquick_lock_path("/run/user/1000", false, 1000), "/tmp/upquick-1000.lock",
               "missing runtime dir", __LINE__);
    expect_str(upquick_lock_path(nullptr, true, 1000), "/tmp/upquick-1000.lock", "null runtime",
               __LINE__);
    expect_str(upquick_lock_path("", true, 1000), "/tmp/upquick-1000.lock", "empty runtime",
               __LINE__);
    const std::string path = upquick_lock_path("/run/user/1000", true, 1000);
    expect(path.find("polybar") == std::string::npos, "lock path is not the polybar lock",
           __LINE__);
    expect_str(upquick_lock_path("/run/user/1000", true, 1000, "Virtual-2"),
               "/run/user/1000/upquick-1000-Virtual-2.lock", "each screen has its own lock",
               __LINE__);
    expect_str(upquick_lock_path("/run/user/1000", true, 1000, "../x"),
               "/run/user/1000/upquick-1000.lock", "a bad screen name keeps the shared lock",
               __LINE__);
}

const char *executable_or(const char *first, const char *second)
{
    if (access(first, X_OK) == 0)
        return first;
    return second;
}

bool has_live_sleep_child()
{
    DIR *dir = opendir("/proc");
    if (dir == nullptr)
        return false;
    const int self = static_cast<int>(getpid());
    bool found = false;
    while (const dirent *entry = readdir(dir)) {
        if (entry->d_name[0] < '1' || entry->d_name[0] > '9')
            continue;
        char path[64];
        if (std::snprintf(path, sizeof path, "/proc/%s/stat", entry->d_name)
            >= static_cast<int>(sizeof path))
            continue;
        FILE *file = std::fopen(path, "r");
        if (file == nullptr)
            continue;
        char buf[512];
        const std::size_t n = std::fread(buf, 1, sizeof buf - 1, file);
        std::fclose(file);
        if (n == 0)
            continue;
        buf[n] = '\0';
        const char *open_paren = std::strchr(buf, '(');
        const char *close_paren = std::strrchr(buf, ')');
        if (open_paren == nullptr || close_paren == nullptr || close_paren <= open_paren + 1)
            continue;
        if (close_paren[1] != ' ' || close_paren[2] == '\0' || close_paren[3] != ' ')
            continue;
        const char state = close_paren[2];
        const int ppid = std::atoi(close_paren + 4);
        if (ppid != self || state == 'Z')
            continue;
        const std::string comm(open_paren + 1, close_paren);
        if (comm == "sleep")
            found = true;
    }
    closedir(dir);
    return found;
}

void expect_under(std::chrono::steady_clock::duration elapsed, int limit_ms, const char *text,
                  int line)
{
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
    if (ms < limit_ms)
        return;
    std::fprintf(stderr, "fail strut_test.cc:%d: %s elapsed=%lldms limit=%dms\n", line, text,
                 static_cast<long long>(ms), limit_ms);
    ++g_failures;
}

void check_capture()
{
    const char *echo_bin = executable_or("/bin/echo", "/usr/bin/echo");
    const char *sleep_bin = executable_or("/bin/sleep", "/usr/bin/sleep");
    expect(access(echo_bin, X_OK) == 0, "echo binary", __LINE__);
    expect(access(sleep_bin, X_OK) == 0, "sleep binary", __LINE__);

    const auto echo_begin = std::chrono::steady_clock::now();
    const auto echo_deadline = echo_begin + std::chrono::milliseconds(500);
    const ProcessCapture echo =
        capture_process_output(echo_bin, {echo_bin, "pin-ok"}, echo_deadline);
    const auto echo_elapsed = std::chrono::steady_clock::now() - echo_begin;
    expect_str(echo.text, "pin-ok\n", "echo stdout", __LINE__);
    expect(echo.unreaped_pid < 0, "echo child is reaped", __LINE__);
    expect_under(echo_elapsed, 300, "echo returns well inside the deadline", __LINE__);
    expect(std::chrono::steady_clock::now() < echo_deadline, "echo deadline still ahead", __LINE__);

    const auto sleep_begin = std::chrono::steady_clock::now();
    const auto sleep_deadline = sleep_begin + std::chrono::milliseconds(80);
    const ProcessCapture slow =
        capture_process_output(sleep_bin, {sleep_bin, "30"}, sleep_deadline);
    const auto sleep_elapsed = std::chrono::steady_clock::now() - sleep_begin;
    expect(slow.text.empty(), "sleep past the deadline returns empty", __LINE__);
    expect_under(sleep_elapsed, 300, "sleep capture finishes under 300 ms", __LINE__);
    if (slow.unreaped_pid > 0) {
        for (int i = 0; i < 10; ++i) {
            if (reap_child_nowait(slow.unreaped_pid))
                break;
            poll(nullptr, 0, 5);
        }
    }
    expect(!has_live_sleep_child(), "deadline kill does not leave a live sleep", __LINE__);
    if (slow.unreaped_pid > 0 && !reap_child_nowait(slow.unreaped_pid)) {
        kill(slow.unreaped_pid, SIGKILL);
        reap_child_nowait(slow.unreaped_pid);
    }

    const auto past_begin = std::chrono::steady_clock::now();
    const ProcessCapture missed = capture_process_output(
        sleep_bin, {sleep_bin, "30"}, past_begin - std::chrono::milliseconds(20));
    const auto past_elapsed = std::chrono::steady_clock::now() - past_begin;
    expect(missed.text.empty(), "past deadline returns empty", __LINE__);
    expect(missed.unreaped_pid < 0, "past deadline does not fork", __LINE__);
    expect_under(past_elapsed, 50, "past deadline returns under 50 ms", __LINE__);
    expect(!has_live_sleep_child(), "past deadline does not leave a live sleep", __LINE__);
}

void check_flock()
{
    char name[] = "/tmp/upquick-locktest-XXXXXX";
    const int held = mkstemp(name);
    expect(held >= 0, "temp lock file", __LINE__);
    if (held < 0)
        return;
    expect(upquick_lock_fd(held, 200), "first lock", __LINE__);
    const int rival = open(name, O_RDWR | O_CLOEXEC);
    expect(rival >= 0, "second descriptor", __LINE__);
    if (rival >= 0) {
        expect(!upquick_lock_fd(rival, 150), "busy lock times out", __LINE__);
        close(held);
        expect(upquick_lock_fd(rival, 200), "lock after release", __LINE__);
        close(rival);
    } else {
        close(held);
    }
    unlink(name);
}

} // namespace

int main()
{
    // This test does not open a display. DISPLAY is irrelevant here.
    check_strut();
    check_pin();
    check_select();
    check_lock_path();
    check_flock();
    check_capture();
    if (g_failures != 0) {
        std::fprintf(stderr, "upquick: strut_test %d failed\n", g_failures);
        return 1;
    }
    std::printf("upquick: strut_test ok\n");
    return 0;
}
