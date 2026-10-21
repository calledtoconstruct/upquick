#include "bar/placement.h"
#include "bar/strut.h"
#include "lock.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <fcntl.h>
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
    if (g_failures != 0) {
        std::fprintf(stderr, "upquick: strut_test %d failed\n", g_failures);
        return 1;
    }
    std::printf("upquick: strut_test ok\n");
    return 0;
}
