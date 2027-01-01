#include "bar/icons.h"
#include "bar/layout.h"
#include "menu/dismiss.h"
#include "data/actions.h"
#include "data/battery.h"
#include "data/cpu.h"
#include "data/disk.h"
#include "data/i3.h"
#include "data/memory.h"
#include "data/network.h"
#include "data/theme.h"
#include "data/time.h"
#include "data/volume.h"

#include <cstdio>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

namespace {

int g_failures = 0;

void fail(int line, const char *text)
{
    std::fprintf(stderr, "fail row_test.cc:%d: %s\n", line, text);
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
    std::fprintf(stderr, "fail row_test.cc:%d: %s actual=%d wanted=%d\n", line, text, actual, wanted);
    ++g_failures;
}

void expect_str(const std::string &actual, const std::string &wanted, const char *text, int line)
{
    if (actual == wanted)
        return;
    std::fprintf(stderr, "fail row_test.cc:%d: %s actual=\"%s\" wanted=\"%s\"\n", line, text,
                 actual.c_str(), wanted.c_str());
    ++g_failures;
}

const ModuleView *find_id(const std::vector<ModuleView> &modules, const std::string &id)
{
    for (const ModuleView &module : modules) {
        if (module.id == id)
            return &module;
    }
    return nullptr;
}

std::vector<std::string> ids_of(const std::vector<ModuleView> &modules)
{
    std::vector<std::string> ids;
    for (const ModuleView &module : modules)
        ids.push_back(module.id);
    return ids;
}

std::vector<std::string> texts_of(const std::vector<ModuleView> &modules, const std::string &id)
{
    std::vector<std::string> texts;
    for (const ModuleView &module : modules) {
        if (module.id == id)
            texts.push_back(module.text);
    }
    return texts;
}

void expect_ids(const std::vector<std::string> &actual, const std::vector<std::string> &wanted,
                const char *text, int line)
{
    if (actual == wanted)
        return;
    std::fprintf(stderr, "fail row_test.cc:%d: %s\n", line, text);
    ++g_failures;
}

void check_labels()
{
    CpuSnapshot cpu = cpu_from_percent(7, 1);
    expect_str(cpu_label(cpu), " 7%", "cpu width 2", __LINE__);
    cpu = cpu_from_percent(42, 2);
    expect_str(cpu_label(cpu), "42%", "cpu 42", __LINE__);
    cpu = cpu_from_percent(100, 3);
    expect_str(cpu_label(cpu), "100%", "cpu 100", __LINE__);
    expect_str(cpu_json(cpu), "{\"source\":\"cpu\",\"seq\":3,\"available\":true,\"percent\":100}",
               "cpu json", __LINE__);

    CpuTimes previous;
    previous.ok = true;
    previous.idle = 100;
    previous.total = 100;
    CpuTimes next = previous;
    next.idle = 150;
    next.total = 200;
    expect_int(cpu_percent_delta(previous, next), 50, "cpu delta", __LINE__);

    const MemorySnapshot memory = memory_from_kib(8ull * 1024ull * 1024ull, 6815744ull, 1);
    expect_str(memory.text, "1.50 GiB", "memory gib", __LINE__);
    expect_int(memory.percent, 18, "memory percent", __LINE__);
    expect_str(memory_label(memory), "1.50 GiB", "memory label", __LINE__);
    expect_str(memory_json(memory),
               "{\"source\":\"memory\",\"seq\":1,\"available\":true,\"percent\":18,\"text\":\"1.50 GiB\"}",
               "memory json", __LINE__);
    expect_str(memory_used_text(100ull * 1024ull), "100 MiB", "memory mib", __LINE__);

    DiskSpace space;
    space.ok = true;
    space.total = 200;
    space.free = 50;
    const DiskSnapshot disk = disk_from_space(space, 1);
    expect_int(disk.free_percent, 25, "disk free", __LINE__);
    expect_str(disk_label(disk), "25%", "disk label", __LINE__);
    const std::string disk_text = disk_json(disk);
    expect_str(disk_text, "{\"source\":\"disk\",\"seq\":1,\"available\":true,\"freePercent\":25}",
               "disk json", __LINE__);
    expect(disk_text.find("path") == std::string::npos, "disk json has no path key", __LINE__);
    expect(disk_text.find('/') == std::string::npos, "disk json has no path", __LINE__);

    WirelessReading down;
    const NetworkSnapshot disconnected = network_from_reading(down, 1);
    expect_str(network_label(disconnected), "down", "network down", __LINE__);
    expect(network_label_urgent(disconnected), "down is urgent", __LINE__);
    expect_str(network_json(disconnected),
               "{\"source\":\"network\",\"seq\":1,\"available\":true,\"up\":false,\"signal\":null}",
               "network down json", __LINE__);
    expect(network_json(disconnected).find("interface") == std::string::npos, "no interface", __LINE__);

    WirelessReading up;
    up.up = true;
    up.signal_known = true;
    up.signal = 80;
    const NetworkSnapshot connected = network_from_reading(up, 2);
    expect_str(network_label(connected), "80%", "network signal", __LINE__);
    expect(!network_label_urgent(connected), "signal is not urgent", __LINE__);

    WirelessReading wired;
    wired.up = true;
    wired.signal_known = false;
    const NetworkSnapshot cable = network_from_reading(wired, 3);
    expect_str(network_label(cable), "up", "wired network is up", __LINE__);
    expect(!network_label_urgent(cable), "wired network is not urgent", __LINE__);
    expect_str(network_json(cable),
               "{\"source\":\"network\",\"seq\":3,\"available\":true,\"up\":true,\"signal\":null}",
               "wired network json", __LINE__);

    char net_root[] = "/tmp/upquick-net-XXXXXX";
    if (mkdtemp(net_root) == nullptr) {
        fail(__LINE__, "wired network fixture");
    } else {
        const std::string root = net_root;
        mkdir((root + "/proc").c_str(), 0755);
        mkdir((root + "/proc/net").c_str(), 0755);
        mkdir((root + "/sys").c_str(), 0755);
        mkdir((root + "/sys/class").c_str(), 0755);
        mkdir((root + "/sys/class/net").c_str(), 0755);
        mkdir((root + "/sys/class/net/eth0").c_str(), 0755);
        {
            std::ofstream wireless(root + "/proc/net/wireless");
            wireless << "Inter-| sta-|   Quality        |   Discarded packets\n";
            wireless << " face | tus | link level noise |  nwid  crypt   frag\n";
        }
        {
            std::ofstream state(root + "/sys/class/net/eth0/operstate");
            state << "up\n";
        }
        setenv("UPQUICK_NET_ROOT", root.c_str(), 1);
        const NetworkSnapshot live = read_network(4);
        unsetenv("UPQUICK_NET_ROOT");
        expect(live.up, "wired fixture is up", __LINE__);
        expect(!live.signal_known, "wired fixture has no signal", __LINE__);
        expect_str(network_label(live), "up", "wired fixture label", __LINE__);
    }
}

void check_battery()
{
    BatteryReading low;
    low.present = true;
    low.percent = 15;
    low.state = BatteryState::Discharging;
    const BatterySnapshot discharging = battery_from_reading(low, 1);
    expect(discharging.available, "battery present", __LINE__);
    expect(discharging.low, "15 discharging is low", __LINE__);
    expect(battery_label_urgent(discharging), "low label is urgent", __LINE__);
    expect_str(battery_label(discharging), "! 15%", "urgent battery form", __LINE__);
    expect_str(battery_json(discharging),
               "{\"source\":\"battery\",\"seq\":1,\"available\":true,\"percent\":15,\"charging\":false,"
               "\"state\":\"discharging\",\"low\":true}",
               "battery json", __LINE__);
    expect(battery_json(discharging).find("BAT") == std::string::npos, "no battery name", __LINE__);

    low.state = BatteryState::Charging;
    const BatterySnapshot charging = battery_from_reading(low, 2);
    expect(!charging.low, "charging 15 is not low", __LINE__);
    expect_str(battery_label(charging), "15%", "charging label", __LINE__);
    expect(!battery_label_urgent(charging), "charging is not urgent", __LINE__);

    low.state = BatteryState::Discharging;
    low.percent = 16;
    expect(!battery_from_reading(low, 3).low, "16 is not low", __LINE__);

    const BatterySnapshot missing = battery_missing(4);
    expect(!missing.available, "missing battery is not available", __LINE__);
    expect_str(battery_json(missing),
               "{\"source\":\"battery\",\"seq\":4,\"available\":false,\"reason\":\"missing\"}",
               "missing battery json", __LINE__);
}

void check_volume()
{
    VolumeSink sink;
    sink.present = true;
    sink.percent = 40;
    sink.muted = false;
    volume_change(&sink, 5);
    expect_int(sink.percent, 45, "volume step 5", __LINE__);
    expect(!sink.muted, "step does not mute", __LINE__);

    sink.percent = 98;
    volume_change(&sink, 5);
    expect_int(sink.percent, 100, "volume clamps at 100", __LINE__);
    volume_change(&sink, 5);
    expect_int(sink.percent, 100, "volume stays at 100", __LINE__);

    sink.percent = 3;
    volume_change(&sink, -5);
    expect_int(sink.percent, 0, "volume clamps at 0", __LINE__);
    volume_change(&sink, -5);
    expect_int(sink.percent, 0, "volume stays at 0", __LINE__);

    sink.percent = 10;
    sink.muted = true;
    volume_set(&sink, 73);
    expect_int(sink.percent, 73, "set writes the level", __LINE__);
    expect(sink.muted, "set keeps mute", __LINE__);
    volume_set(&sink, 250);
    expect_int(sink.percent, 100, "set clamps high", __LINE__);
    volume_set(&sink, -4);
    expect_int(sink.percent, 0, "set clamps low", __LINE__);
    VolumeSink unset;
    volume_set(&unset, 20);
    expect(!unset.present && unset.percent == 0, "set does not invent a sink", __LINE__);

    int level = -1;
    expect(volume_level_id("volume-set-0", &level) && level == 0, "level 0", __LINE__);
    expect(volume_level_id("volume-set-40", &level) && level == 40, "level 40", __LINE__);
    expect(volume_level_id("volume-set-100", &level) && level == 100, "level 100", __LINE__);
    expect(!volume_level_id("volume-set-101", nullptr), "101 is not a level", __LINE__);
    expect(!volume_level_id("volume-set-00", nullptr), "leading zero is not a level", __LINE__);
    expect(!volume_level_id("volume-set-", nullptr), "empty level is not a level", __LINE__);
    expect(!volume_level_id("volume-set-7a", nullptr), "junk is not a level", __LINE__);
    expect(!volume_level_id("volume-up", nullptr), "step is not a level id", __LINE__);
    expect(known_command("volume-set-40"), "level id is a command", __LINE__);
    expect(!known_command("volume-set-101"), "101 is not a command", __LINE__);

    sink.muted = false;
    volume_toggle_mute(&sink);
    expect(sink.muted, "mute toggles on", __LINE__);
    expect_int(sink.percent, 0, "mute keeps the level", __LINE__);
    volume_toggle_mute(&sink);
    expect(!sink.muted, "mute toggles off", __LINE__);

    sink.percent = 40;
    sink.muted = true;
    const VolumeSnapshot muted = volume_snapshot(sink, 2);
    expect_str(volume_label(muted), "Muted", "muted label", __LINE__);
    expect(volume_label_urgent(muted), "muted is urgent", __LINE__);
    const std::string muted_json = volume_json(muted);
    expect_str(muted_json, "{\"source\":\"volume\",\"seq\":2,\"available\":true,\"percent\":40,\"muted\":true}",
               "muted json", __LINE__);
    expect(muted_json.find("name") == std::string::npos, "volume json has no sink name", __LINE__);
    expect(muted_json.find("sink") == std::string::npos, "volume json has no sink", __LINE__);

    VolumeSink missing;
    volume_change(&missing, 5);
    volume_toggle_mute(&missing);
    expect(!missing.present, "missing sink stays missing", __LINE__);
    expect_int(missing.percent, 0, "missing sink does not gain a level", __LINE__);
    const VolumeSnapshot unavailable = volume_snapshot(missing, 1);
    expect(!unavailable.available, "missing sink is not available", __LINE__);
    expect_str(volume_json(unavailable),
               "{\"source\":\"volume\",\"seq\":1,\"available\":false,\"reason\":\"unavailable\"}",
               "missing sink json", __LINE__);
}

void check_commands()
{
    const std::string home = "/home/user";
    const std::vector<std::string> menu = command_argv("system-menu", home);
    const std::vector<std::string> monitor = command_argv("system-monitor", home);
    const std::vector<std::string> disk = command_argv("disk-usage", home);
    const std::vector<std::string> wifi = command_argv("wifi", home);
    expect(menu == std::vector<std::string>{"/usr/local/share/up/configs/scripts/system-menu.sh"},
           "system-menu argv", __LINE__);
    expect(monitor
               == std::vector<std::string>{"dex", "--term", "alacritty",
                                            "/home/user/.local/share/applications/system-monitor.desktop"},
           "system-monitor argv", __LINE__);
    expect(disk
               == std::vector<std::string>{"alacritty", "--class", "up-disk", "-e", "ncdu", "/home/user"},
           "disk-usage argv", __LINE__);
    expect(!ActionRunner{}.uses_replacement("disk-usage"), "built-in disk-usage is not a replacement",
           __LINE__);
    ActionRunner replaced;
    expect(replaced.replace_argv("disk-usage", {"/usr/bin/true"}), "disk-usage accepts a replacement",
           __LINE__);
    expect(replaced.uses_replacement("disk-usage"), "replaced disk-usage is marked", __LINE__);
    expect(wifi
               == std::vector<std::string>{"dex", "--term", "alacritty",
                                            "/home/user/.local/share/applications/wifi-controls.desktop"},
           "wifi argv", __LINE__);
    expect(command_argv("volume-up", home).empty(), "volume-up is not a spawn", __LINE__);
    expect(command_argv("volume-set-40", home).empty(), "level id is not a spawn", __LINE__);
    expect(!ActionRunner{}.replace_argv("volume-set-40", {"/usr/bin/true"}),
           "config cannot replace a level id", __LINE__);
    expect(ActionRunner{}.classify("volume-set-40", home) == CommandKind::Internal,
           "level id stays internal", __LINE__);
    expect(argv_uses_shell({"/bin/sh", "-c", "true"}), "shell argv is recognized", __LINE__);
    expect(argv_uses_shell({"/usr/bin/dash", "script.sh"}), "usr bin dash is a shell argv", __LINE__);
    expect(argv_uses_shell({"/usr/bin/dash", "-lc", "true"}), "dash -lc is a shell argv", __LINE__);

    const std::vector<std::vector<std::string>> all = {menu, monitor, disk, wifi};
    for (const std::vector<std::string> &argv : all)
        expect(!argv_uses_shell(argv), "command argv has no sh and no -c", __LINE__);

    int hooks = 0;
    ActionRunner runner;
    runner.hook_user = &hooks;
    runner.hook = [](const std::vector<std::string> &, void *user) {
        *static_cast<int *>(user) += 1;
    };
    expect(runner.run("system-menu", home), "record menu", __LINE__);
    expect(runner.run("system-monitor", home), "record monitor", __LINE__);
    expect(runner.run("disk-usage", home), "record disk", __LINE__);
    expect(runner.run("wifi", home), "record wifi", __LINE__);
    expect(!runner.run("volume-up", home), "volume-up records nothing", __LINE__);
    expect_int(hooks, 4, "four recorded spawns", __LINE__);
    expect_int(runner.posix_spawns, 0, "hook does not posix_spawn", __LINE__);
    expect(runner.recorded.size() == 4, "four argv records", __LINE__);
    if (runner.recorded.size() == 4) {
        expect(runner.recorded[0] == menu, "recorded menu", __LINE__);
        expect(runner.recorded[1] == monitor, "recorded monitor", __LINE__);
        expect(runner.recorded[2] == disk, "recorded disk", __LINE__);
        expect(runner.recorded[3] == wifi, "recorded wifi", __LINE__);
    }
}

void check_spawn_failure()
{
    int hooks = 0;
    ActionRunner hooked;
    hooked.hook_user = &hooks;
    hooked.hook = [](const std::vector<std::string> &, void *user) {
        *static_cast<int *>(user) += 1;
    };
    expect(hooked.spawn_argv({"up-version", "--notify"}), "hook records the version argv", __LINE__);
    expect_int(hooks, 1, "version hook ran once", __LINE__);
    expect_int(hooked.posix_spawns, 0, "version hook does not posix_spawn", __LINE__);
    expect(hooked.recorded.size() == 1 && hooked.recorded[0] == std::vector<std::string>{"up-version", "--notify"},
           "version argv is recorded", __LINE__);
    expect(!hooked.spawn_argv({"/bin/sh", "-c", "true"}), "hook still refuses a shell argv", __LINE__);
    expect_int(hooks, 1, "a refused shell argv does not call the hook", __LINE__);

    ActionRunner real;
    expect(!real.spawn_argv({"upquick-no-such-up-version", "--notify"}),
           "a missing program is a failed spawn", __LINE__);
    expect_int(real.posix_spawns, 0, "a failed spawn is not counted", __LINE__);
    expect(real.recorded.size() == 1, "a failed spawn still records the argv", __LINE__);
    expect(real.spawn_argv({"/bin/true"}), "an installed program spawns", __LINE__);
    expect_int(real.posix_spawns, 1, "a successful spawn is counted", __LINE__);
    real.wait_children();
    expect(!real.spawn_argv({"/bin/sh", "-c", "true"}), "posix_spawn still refuses a shell", __LINE__);
}

void check_clicks()
{
    expect(module_click("system-menu").id == "system-menu", "menu click", __LINE__);
    expect(module_click("cpu").id == "system-monitor", "cpu click", __LINE__);
    expect(module_click("filesystem").id == "disk-usage", "filesystem click", __LINE__);
    expect(module_click("network").id == "wifi", "network click", __LINE__);
    const char *closed[] = {"memory", "volume", "battery", "weather", "world-clock", "date"};
    for (const char *id : closed) {
        const ClickResult click = module_click(id);
        expect(!click.command, "no card and no extra command", __LINE__);
        expect(click.id.empty(), "closed module has no argv id", __LINE__);
    }
}

void check_press()
{
    const PressResult menu = module_press("system-menu");
    expect(menu.kind == PressKind::Command && menu.close, "menu closes and runs", __LINE__);
    expect_str(menu.id, "system-menu", "menu command", __LINE__);
    const PressResult cpu = module_press("cpu");
    expect(cpu.kind == PressKind::Command && cpu.close, "cpu closes and runs", __LINE__);
    expect_str(cpu.id, "system-monitor", "cpu command", __LINE__);
    const PressResult filesystem = module_press("filesystem");
    expect(filesystem.kind == PressKind::Command && filesystem.close, "filesystem closes and runs", __LINE__);
    expect_str(filesystem.id, "disk-usage", "filesystem command", __LINE__);
    const PressResult network = module_press("network");
    expect(network.kind == PressKind::Command && network.close, "network closes and runs", __LINE__);
    expect_str(network.id, "wifi", "network command", __LINE__);

    const PressResult memory = module_press("memory");
    expect(memory.kind == PressKind::Close && memory.close && memory.id.empty(), "memory only closes",
           __LINE__);
    const PressResult battery = module_press("battery");
    expect(battery.kind == PressKind::Close && battery.close && battery.id.empty(), "battery only closes",
           __LINE__);

    const PressResult monitors = module_press("monitors", true);
    expect(monitors.kind == PressKind::Surface && !monitors.close, "monitors opens its card", __LINE__);
    expect_str(monitors.id, "monitors", "monitors card id", __LINE__);
    const PressResult bluetooth = module_press("bluetooth", true);
    expect(bluetooth.kind == PressKind::Surface && !bluetooth.close, "bluetooth opens its card", __LINE__);
    expect_str(bluetooth.id, "bluetooth", "bluetooth card id", __LINE__);
    const PressResult monitors_idle = module_press("monitors");
    expect(monitors_idle.kind == PressKind::None && monitors_idle.id.empty(),
           "monitors stays closed until its card is loaded", __LINE__);
    const PressResult bluetooth_idle = module_press("bluetooth");
    expect(bluetooth_idle.kind == PressKind::None && bluetooth_idle.id.empty(),
           "bluetooth stays closed until its card is loaded", __LINE__);

    const char *idle[] = {"date", "volume", "weather", "world-clock", "mode", "workspace"};
    for (const char *id : idle) {
        const PressResult press = module_press(id);
        expect(press.kind == PressKind::None && !press.close && press.id.empty(), "click does not open",
               __LINE__);
    }
}

void check_window()
{
    expect_str(i3_subscribe_payload(), "[\"workspace\",\"mode\",\"window\"]", "subscribe window", __LINE__);

    std::set<int> ids;
    ids.insert(7);
    expect(!i3_window_fullscreen_ids("{\"change\":\"focus\"}", &ids), "missing container does not write",
           __LINE__);
    expect(ids.size() == 1 && ids.count(7) == 1, "missing container leaves the set", __LINE__);

    ids.clear();
    const std::string on =
        "{\"change\":\"fullscreen_mode\",\"container\":{\"id\":4,\"fullscreen_mode\":1,\"name\":\"secret\","
        "\"app_id\":\"browser\",\"output\":\"HDMI-1\",\"window_title\":\"secret\"}}";
    expect(i3_window_fullscreen_ids(on, &ids), "fullscreen change writes", __LINE__);
    expect(ids.count(4) == 1 && ids.size() == 1, "fullscreen on", __LINE__);
    expect(!i3_window_fullscreen_ids(
               "{\"change\":\"fullscreen_mode\",\"container\":{\"fullscreen_mode\":0}}", &ids),
           "no numeric container id does not clear", __LINE__);
    expect(ids.count(4) == 1, "set unchanged without an id", __LINE__);
    expect(!i3_window_fullscreen_ids(
               "{\"change\":\"fullscreen_mode\",\"container\":{\"id\":\"4\",\"fullscreen_mode\":0}}", &ids),
           "string container id does not clear", __LINE__);
    expect(!i3_window_fullscreen_ids(
               "{\"change\":\"focus\",\"container\":{\"id\":4,\"fullscreen_mode\":0,\"name\":\"secret\","
               "\"output\":\"HDMI-1\"}}",
               &ids),
           "other change does not clear", __LINE__);
    expect(ids.count(4) == 1, "still on", __LINE__);
    expect(i3_window_fullscreen_ids(
               "{\"change\":\"fullscreen_mode\",\"container\":{\"id\":4,\"fullscreen_mode\":0}}", &ids),
           "leaving fullscreen writes", __LINE__);
    expect(ids.empty(), "fullscreen off", __LINE__);
    expect(i3_window_fullscreen_ids("{\"change\":\"focus\",\"container\":{\"id\":4,\"fullscreen_mode\":1}}",
                                    &ids),
           "other change sets when fullscreen is on", __LINE__);
    expect(ids.count(4) == 1, "now on", __LINE__);

    std::set<int> both;
    expect(i3_window_fullscreen_ids(
               "{\"change\":\"fullscreen_mode\",\"container\":{\"id\":1,\"fullscreen_mode\":1}}", &both),
           "container 1 fullscreen", __LINE__);
    expect(!both.empty(), "fullscreen() true after container 1", __LINE__);
    expect(!i3_window_fullscreen_ids(
               "{\"change\":\"fullscreen_mode\",\"container\":{\"id\":2,\"fullscreen_mode\":0}}", &both),
           "container 2 off does not change the flag", __LINE__);
    expect(both.count(1) == 1 && both.count(2) == 0, "fullscreen() stays true", __LINE__);
    expect(i3_window_fullscreen_ids(
               "{\"change\":\"fullscreen_mode\",\"container\":{\"id\":1,\"fullscreen_mode\":0}}", &both),
           "container 1 fullscreen off", __LINE__);
    expect(both.empty(), "fullscreen() becomes false", __LINE__);

    I3Snapshot snapshot;
    snapshot.seq = 4;
    snapshot.available = true;
    snapshot.mode = "default";
    const std::string text = i3_json(snapshot);
    expect(text.find("fullscreen") == std::string::npos, "snapshot has no fullscreen", __LINE__);
    expect(text.find("secret") == std::string::npos, "snapshot has no window name", __LINE__);
    expect(text.find("app_id") == std::string::npos, "snapshot has no app id", __LINE__);
    expect(text.find("output") == std::string::npos, "snapshot has no output", __LINE__);
}

void check_row()
{
    CivilTime civil;
    civil.year = 2026;
    civil.month = 10;
    civil.day = 21;
    civil.hour = 15;
    civil.minute = 4;
    civil.second = 9;
    civil.epoch_ms = 1000;
    const TimeSnapshot time = time_from_civil(civil, 1);
    expect_str(time.text, "2026-10-21 15:04", "date text", __LINE__);
    expect_str(date_label(time), "2026-10-21 15:04", "date label", __LINE__);
    expect_str(time_json(time),
               "{\"source\":\"time\",\"seq\":1,\"available\":true,\"epochMs\":1000,"
               "\"text\":\"2026-10-21 15:04\",\"iso\":\"2026-10-21T15:04:09\","
               "\"year\":2026,\"month\":10,\"day\":21,\"hour\":15,\"minute\":4}",
               "time json", __LINE__);
    expect_str(theme_json(default_theme(1)),
               "{\"source\":\"theme\",\"seq\":1,\"available\":true,\"background\":\"#1e1e2e\","
               "\"foreground\":\"#cdd6f4\",\"accent\":\"#89b4fa\",\"urgent\":\"#f38ba8\","
               "\"fontFamily\":\"DejaVu Sans Mono\",\"iconFontFamily\":\"Symbols Nerd Font\","
               "\"fontSize\":13}",
               "theme json", __LINE__);

    BarFacts facts;
    facts.time = time;
    facts.cpu = cpu_from_percent(42, 1);
    facts.memory = memory_from_kib(204800, 102400, 1);
    DiskSpace space;
    space.ok = true;
    space.total = 200;
    space.free = 50;
    facts.disk = disk_from_space(space, 1);
    WirelessReading up;
    up.up = true;
    up.signal_known = true;
    up.signal = 80;
    facts.network = network_from_reading(up, 1);
    VolumeSink sink;
    sink.present = true;
    sink.percent = 40;
    sink.muted = false;
    facts.volume = volume_snapshot(sink, 1);
    BatteryReading reading;
    reading.present = true;
    reading.percent = 15;
    reading.state = BatteryState::Discharging;
    facts.battery = battery_from_reading(reading, 1);
    facts.theme = default_theme(1);
    facts.weather_available = false;

    const std::string payload =
        "["
        "{\"id\":1,\"num\":10,\"name\":\"10\",\"visible\":true,\"focused\":false,\"urgent\":false,"
        "\"rect\":{\"x\":1920,\"y\":0,\"width\":100,\"height\":100},\"output\":\"HDMI-1\","
        "\"window_title\":\"secret\"},"
        "{\"id\":2,\"num\":3,\"name\":\"web\",\"visible\":true,\"focused\":false,\"urgent\":true,"
        "\"output\":\"eDP-1\",\"rect\":{\"x\":0,\"y\":0,\"width\":10,\"height\":10}},"
        "{\"id\":3,\"num\":1,\"name\":\"1\",\"visible\":true,\"focused\":true,\"urgent\":false,"
        "\"output\":\"eDP-1\"}"
        "]";
    std::vector<I3Workspace> workspaces;
    expect(i3_parse_workspaces(payload, &workspaces), "parse workspaces", __LINE__);
    expect_int(static_cast<int>(workspaces.size()), 3, "three workspaces", __LINE__);
    expect_int(workspaces[0].index, 10, "first parsed workspace is 10", __LINE__);
    expect_str(workspaces[0].output, "HDMI-1", "the struct keeps the output", __LINE__);
    for (I3Workspace &workspace : workspaces) {
        if (workspace.focused)
            workspace.occupied = true;
    }
    facts.i3.seq = 1;
    facts.i3.available = true;
    facts.i3.mode = "default";
    facts.i3.workspaces = workspaces;

    const std::string i3_text = i3_json(facts.i3);
    expect(i3_text.find("\"index\":10") != std::string::npos, "index 10 is the workspace number", __LINE__);
    expect(i3_text.find("\"index\":3") != std::string::npos, "index 3 is not renumbered", __LINE__);
    expect(i3_text.find("\"index\":1") != std::string::npos, "index 1", __LINE__);
    expect(i3_text.find("HDMI") == std::string::npos, "no output name", __LINE__);
    expect(i3_text.find("secret") == std::string::npos, "no window title", __LINE__);
    expect(i3_text.find("1920") == std::string::npos, "no coordinate", __LINE__);
    expect(i3_text.find("output") == std::string::npos, "no output key", __LINE__);
    expect(i3_text.find("rect") == std::string::npos, "no rect", __LINE__);
    expect(i3_text.find("title") == std::string::npos, "no title key", __LINE__);
    expect(i3_text.find("fullscreen") == std::string::npos, "no fullscreen field", __LINE__);

    const BarRow row = build_bar_row(facts);
    expect_int(row.height, 32, "height stays 32", __LINE__);
    expect_str(row.background, "#1e1e2e", "background", __LINE__);
    expect_str(row.foreground, "#cdd6f4", "foreground", __LINE__);
    expect_str(row.separator, "|", "separator", __LINE__);
    expect_str(row.separator_color, "#89b4fa", "separator accent", __LINE__);
    expect_str(row.urgent, "#f38ba8", "urgent", __LINE__);
    expect_ids(ids_of(row.left), {"system-menu", "workspace", "workspace", "workspace"}, "left order",
               __LINE__);
    expect_ids(ids_of(row.right),
               {"cpu", "memory", "filesystem", "network", "monitors", "bluetooth", "volume", "battery",
                "weather", "world-clock", "date"},
               "right order", __LINE__);
    const std::vector<std::string> parsed = parse_plugin_order("date\n# note\nvolume\nnope\nvolume\n");
    expect(parsed == std::vector<std::string>{"date", "volume"}, "order file keeps known plugins", __LINE__);
    const std::vector<std::string> hardware = parse_plugin_order("monitors\nbluetooth\n");
    expect(hardware == std::vector<std::string>{"monitors", "bluetooth"},
           "order file keeps the hardware chips", __LINE__);
    const BarRow custom = build_bar_row(facts, {"date", "volume"});
    expect_ids(ids_of(custom.right),
               {"date", "volume", "cpu", "memory", "filesystem", "network", "monitors", "bluetooth",
                "battery", "weather", "world-clock"},
               "named plugins move and the rest stay", __LINE__);
    const std::string dir = "/tmp/upquick-bar-order-" + std::to_string(::getpid());
    ::mkdir(dir.c_str(), 0700);
    const std::string user_file = dir + "/user";
    const std::string system_file = dir + "/system";
    {
        std::ofstream output(system_file);
        output << "date\nvolume\n";
    }
    const std::vector<std::string> from_system = plugin_order_from_paths(user_file, system_file);
    expect(!from_system.empty() && from_system.front() == "date", "system order is the default", __LINE__);
    {
        std::ofstream output(user_file);
        output << "weather\n";
    }
    const std::vector<std::string> from_user = plugin_order_from_paths(user_file, system_file);
    expect(!from_user.empty() && from_user.front() == "weather", "a person's order replaces the default",
           __LINE__);
    ::unlink(user_file.c_str());
    ::unlink(system_file.c_str());
    ::rmdir(dir.c_str());

    const std::vector<std::string> numbers = texts_of(row.left, "workspace");
    expect(numbers == std::vector<std::string>{"1", "3", "10"}, "paint index, not a renumbered position",
           __LINE__);
    expect_str(row.left[1].workspace_name, "1", "focused name", __LINE__);
    expect_str(row.left[1].background, "#89b4fa", "focused chip", __LINE__);
    expect_str(row.left[1].text_color, "#1e1e2e", "focused text", __LINE__);
    expect_str(row.left[2].text, "3", "named workspace paints its number", __LINE__);
    expect_str(row.left[2].workspace_name, "web", "click still uses the i3 name", __LINE__);
    expect_str(row.left[2].background, "#f38ba8", "urgent workspace", __LINE__);
    expect_str(row.left[3].text, "10", "workspace 10", __LINE__);

    const ModuleView *cpu = find_id(row.right, "cpu");
    const ModuleView *memory = find_id(row.right, "memory");
    const ModuleView *filesystem = find_id(row.right, "filesystem");
    const ModuleView *network = find_id(row.right, "network");
    const ModuleView *monitors = find_id(row.right, "monitors");
    const ModuleView *bluetooth = find_id(row.right, "bluetooth");
    const ModuleView *volume = find_id(row.right, "volume");
    const ModuleView *battery = find_id(row.right, "battery");
    const ModuleView *weather = find_id(row.right, "weather");
    const ModuleView *world = find_id(row.right, "world-clock");
    const ModuleView *date = find_id(row.right, "date");
    expect(cpu != nullptr && memory != nullptr && filesystem != nullptr && network != nullptr
               && monitors != nullptr && bluetooth != nullptr && volume != nullptr && battery != nullptr
               && weather != nullptr && world != nullptr && date != nullptr,
           "right modules exist", __LINE__);
    if (cpu == nullptr || memory == nullptr || filesystem == nullptr || network == nullptr || monitors == nullptr
        || bluetooth == nullptr || volume == nullptr || battery == nullptr || weather == nullptr
        || world == nullptr || date == nullptr)
        return;

    expect_str(row.left[0].icon, kIconMenu, "menu icon", __LINE__);
    expect_str(cpu->icon, kIconCpu, "cpu icon", __LINE__);
    expect_str(cpu->text, "42%", "cpu label", __LINE__);
    expect_str(memory->icon, kIconMemory, "memory icon", __LINE__);
    expect_str(memory->text, "100 MiB", "memory label", __LINE__);
    expect_str(filesystem->icon, kIconDisk, "filesystem icon", __LINE__);
    expect_str(filesystem->text, "25%", "filesystem label", __LINE__);
    expect_str(network->icon, kIconNetwork, "network icon", __LINE__);
    expect_str(network->text, "80%", "network label", __LINE__);
    expect_str(monitors->icon, "\uF108 ", "monitor icon", __LINE__);
    expect_str(monitors->text, "Display", "monitor label", __LINE__);
    expect_str(bluetooth->icon, "\uF293 ", "bluetooth icon", __LINE__);
    expect_str(bluetooth->text, "BT", "bluetooth label", __LINE__);
    expect_str(volume->text, "40%", "volume label", __LINE__);
    expect_str(battery->text, "! 15%", "battery urgent label", __LINE__);
    expect_str(battery->text_color, "#f38ba8", "battery urgent color", __LINE__);
    expect_str(weather->text, "\u2014", "weather unavailable", __LINE__);
    expect_str(world->text, "World", "world clock", __LINE__);
    expect_str(date->text, "2026-10-21 15:04", "date label on the row", __LINE__);
    expect_str(date->icon, kIconDate, "date icon", __LINE__);

    facts.time = time_from_civil(civil, 2);
    facts.time.text = "2026-10-21 15:05";
    facts.weather_available = true;
    facts.weather_text = "18\u00b0C";
    facts.i3.mode = "resize";
    const BarRow later = build_bar_row(facts);
    expect_str(find_id(later.right, "world-clock")->text, "World", "world does not tick", __LINE__);
    expect_str(find_id(later.right, "weather")->text, "18\u00b0C", "weather text", __LINE__);
    expect_str(find_id(later.right, "date")->text, "2026-10-21 15:05", "date follows time", __LINE__);
    expect_str(find_id(later.right, "monitors")->text, "Display", "display label does not tick", __LINE__);
    expect_str(find_id(later.right, "bluetooth")->text, "BT", "bluetooth label does not tick", __LINE__);
    expect_str(later.left.back().id, "mode", "mode pill", __LINE__);
    expect_str(later.left.back().text, "resize", "mode text", __LINE__);

    WirelessReading lost;
    facts.network = network_from_reading(lost, 3);
    sink.muted = true;
    facts.volume = volume_snapshot(sink, 3);
    const BarRow urgent = build_bar_row(facts);
    expect_str(find_id(urgent.right, "network")->text, "down", "down label", __LINE__);
    expect_str(find_id(urgent.right, "network")->text_color, "#f38ba8", "down color", __LINE__);
    expect_str(find_id(urgent.right, "volume")->text, "Muted", "muted label on the row", __LINE__);
    expect_str(find_id(urgent.right, "volume")->text_color, "#f38ba8", "muted color", __LINE__);

    expect_str(workspace_scroll_name(workspaces, 1), "web", "next workspace by index", __LINE__);
    expect_int(workspace_scroll_index(workspaces, 1), 3, "next workspace index", __LINE__);
    expect_int(workspace_scroll_index(workspaces, -1), 10, "wrap to workspace 10", __LINE__);
    const std::vector<std::string> shown = workspace_show_argv("Virtual-2", 12);
    expect_int(static_cast<int>(shown.size()), 4, "show argv", __LINE__);
    expect_str(shown[0], "/usr/local/bin/up-desk", "desk program", __LINE__);
    expect_str(shown[1], "show", "show command", __LINE__);
    expect_str(shown[2], "Virtual-2", "clicked screen", __LINE__);
    expect_str(shown[3], "12", "workspace number", __LINE__);
    expect(workspace_show_argv("", 12).empty(), "an unpinned bar does not call up-desk", __LINE__);
    expect(workspace_show_argv("Virtual-2", 0).empty(), "index 0 is not a workspace", __LINE__);
    expect(workspace_show_argv("Virtual-2", 101).empty(), "index 101 is not a workspace", __LINE__);
    ActionRunner desk;
    desk.hook = [](const std::vector<std::string> &, void *) {};
    expect(desk.show_workspace("Virtual-2", 12), "pinned show is recorded", __LINE__);
    expect_int(desk.posix_spawns, 0, "the hook does not spawn", __LINE__);
    expect_int(static_cast<int>(desk.recorded.size()), 1, "one show command", __LINE__);
    expect_str(desk.recorded[0][2], "Virtual-2", "recorded screen", __LINE__);
    expect(!desk.show_workspace("", 12), "empty pin is not a desk command", __LINE__);
    expect_str(workspace_scroll_name(workspaces, -1), "10", "wrap to the highest index", __LINE__);
    std::vector<I3Workspace> wrapped = workspaces;
    wrapped[0].focused = true;
    wrapped[2].focused = false;
    expect_str(workspace_scroll_name(wrapped, 1), "1", "wrap from 10 to 1", __LINE__);
    std::vector<I3Workspace> other_screen(3);
    other_screen[0].name = "11";
    other_screen[0].output = "HDMI-1";
    other_screen[0].index = 11;
    other_screen[0].visible = true;
    other_screen[1].name = "12";
    other_screen[1].output = "HDMI-1";
    other_screen[1].index = 12;
    other_screen[2].name = "13";
    other_screen[2].output = "HDMI-1";
    other_screen[2].index = 13;
    expect_int(workspace_scroll_index(other_screen, 1), 12,
               "a wheel on the other screen steps from the visible workspace", __LINE__);
    expect_str(workspace_scroll_name(other_screen, 1), "12",
               "the other screen's wheel names that next workspace", __LINE__);
    std::vector<I3Workspace> unseen = other_screen;
    unseen[0].visible = false;
    expect_int(workspace_scroll_index(unseen, 1), 11,
               "no visible workspace still starts at the first", __LINE__);
    expect_int(workspace_scroll_index(unseen, -1), 13,
               "no visible workspace still ends at the last", __LINE__);
    expect_str(workspace_command("1"), "workspace \"1\"", "workspace command", __LINE__);
    expect_str(workspace_command("a\"b"), "workspace \"a\\\"b\"", "quoted workspace name", __LINE__);

    const std::string frame = i3_encode(1, payload);
    I3Framer framer;
    framer.append(frame.data(), 4);
    std::uint32_t type = 0;
    std::string body;
    expect(!framer.next(&type, &body), "short header waits", __LINE__);
    framer.append(frame.data() + 4, frame.size() - 4);
    expect(framer.next(&type, &body), "frame completes", __LINE__);
    expect_int(static_cast<int>(type), 1, "frame type", __LINE__);
    expect(body == payload, "frame payload", __LINE__);

    auto cmdline = [](const std::vector<std::string> &args) {
        std::string out;
        for (const std::string &arg : args) {
            out += arg;
            out.push_back('\0');
        }
        return out;
    };
    expect(disk_terminal_cmdline(cmdline({"alacritty", "-e", "ncdu", "/home/user"})),
           "old storage argv is the storage window", __LINE__);
    expect(disk_terminal_cmdline(cmdline({"/usr/bin/alacritty", "--class", "up-disk", "-e", "ncdu", "/home/user"})),
           "classed storage argv is the storage window", __LINE__);
    expect(disk_terminal_cmdline(cmdline({"alacritty", "-e", "/usr/bin/ncdu", "/home/user"})),
           "full ncdu path is the storage window", __LINE__);
    expect(!disk_terminal_cmdline(cmdline({"alacritty"})), "a plain terminal is not storage", __LINE__);
    expect(!disk_terminal_cmdline(cmdline({"alacritty", "-e", "bash"})), "a shell terminal is not storage",
           __LINE__);
    expect(!disk_terminal_cmdline(cmdline({"ncdu", "/home/user"})), "ncdu itself is not the window", __LINE__);
    expect(!disk_terminal_cmdline(cmdline({"bash", "-c", "ncdu"})), "a shell command is not the window",
           __LINE__);

    expect_str(i3_instance_focus_command("up-disk"), "[instance=\"up-disk\"] focus", "storage focus command",
               __LINE__);
    expect(i3_instance_focus_command("up disk").empty(), "instance with a space is refused", __LINE__);
    expect(i3_instance_focus_command("").empty(), "empty instance is refused", __LINE__);
    expect_str(i3_container_focus_command("94489280513"), "[con_id=\"94489280513\"] focus",
               "container focus command", __LINE__);
    expect(i3_container_focus_command("01").empty(), "container id with a leading zero is refused", __LINE__);
    expect(i3_container_focus_command("12;exec").empty(), "container id with a command is refused", __LINE__);
    expect(i3_command_succeeded("[{\"success\":true}]"), "one success focuses", __LINE__);
    expect(!i3_command_succeeded("[{\"success\":false,\"error\":\"No matching container found\"}]"),
           "a miss does not focus", __LINE__);
    expect(!i3_command_succeeded("[]"), "an empty command reply does not focus", __LINE__);
    expect(!i3_command_succeeded("[{\"success\":true},{\"success\":false}]"),
           "a partial command reply does not focus", __LINE__);
    const char *tree =
        "{\"id\":1,\"window\":null,\"nodes\":[],\"floating_nodes\":[{\"id\":94489280513,\"window\":41943046,"
        "\"nodes\":[],\"floating_nodes\":[]}]}";
    expect_str(i3_container_for_window(tree, 41943046), "94489280513", "floating storage window", __LINE__);
    expect(i3_container_for_window(tree, 1).empty(), "a null window is not a client", __LINE__);
    expect(i3_container_for_window(tree, 0).empty(), "window zero is not a client", __LINE__);
    expect(!i3_focus_instance("", "up-disk"), "an empty socket does not focus", __LINE__);
    expect(!i3_focus_x_window("", 41943046), "an empty socket does not focus a window", __LINE__);
}

void check_absent_hardware()
{
    BarFacts facts;
    facts.theme = default_theme(1);
    facts.bluetooth_available = true;
    facts.monitors_available = true;
    VolumeSink sink;
    sink.present = true;
    sink.percent = 40;
    facts.volume = volume_snapshot(sink, 1);
    BatteryReading reading;
    reading.present = true;
    reading.percent = 80;
    reading.state = BatteryState::Discharging;
    facts.battery = battery_from_reading(reading, 1);

    const BarRow present = build_bar_row(facts);
    expect(find_id(present.right, "more") == nullptr, "present hardware has no overflow button", __LINE__);
    expect(find_id(present.right, "battery") != nullptr && find_id(present.right, "bluetooth") != nullptr
               && find_id(present.right, "monitors") != nullptr && find_id(present.right, "volume") != nullptr,
           "present battery, bluetooth, display, and audio stay on the bar", __LINE__);

    facts.battery = battery_missing(1);
    facts.bluetooth_available = false;
    facts.monitors_available = false;
    facts.volume = volume_snapshot(VolumeSink{}, 2);
    facts.weather_available = false;
    const BarRow tucked = build_bar_row(facts);
    expect(find_id(tucked.right, "battery") == nullptr, "a missing battery leaves the bar", __LINE__);
    expect(find_id(tucked.right, "bluetooth") == nullptr, "a missing bluetooth adapter leaves the bar", __LINE__);
    expect(find_id(tucked.right, "monitors") == nullptr, "a missing display leaves the bar", __LINE__);
    expect(find_id(tucked.right, "volume") == nullptr, "a missing audio device leaves the bar", __LINE__);
    expect(find_id(tucked.right, "weather") != nullptr, "weather stays when hardware is absent", __LINE__);
    expect(find_id(tucked.right, "cpu") != nullptr && find_id(tucked.right, "date") != nullptr,
           "cpu and the clock stay when hardware is absent", __LINE__);
    const ModuleView *more = find_id(tucked.right, "more");
    expect(more != nullptr && tucked.right.back().id == "more",
           "absent hardware is tucked under a button on the far right", __LINE__);
    if (more != nullptr)
        expect_str(more->text, "\u22EE", "the overflow button is three vertical dots", __LINE__);
    const PressResult open = module_press("more", true);
    expect(open.kind == PressKind::Surface && !open.close && open.id == "more",
           "the overflow button opens its flyout", __LINE__);
    const PressResult idle = module_press("more");
    expect(idle.kind == PressKind::None && idle.id.empty(), "the flyout stays closed until it is loaded",
           __LINE__);

    facts.battery = battery_from_reading(reading, 3);
    facts.bluetooth_available = false;
    facts.monitors_available = true;
    facts.volume = volume_snapshot(sink, 3);
    const BarRow bluetooth_only = build_bar_row(facts);
    expect(find_id(bluetooth_only.right, "bluetooth") == nullptr, "only the missing adapter leaves the bar",
           __LINE__);
    expect(find_id(bluetooth_only.right, "battery") != nullptr && find_id(bluetooth_only.right, "monitors") != nullptr
               && find_id(bluetooth_only.right, "volume") != nullptr,
           "present hardware stays beside one missing adapter", __LINE__);
    expect(bluetooth_only.right.back().id == "more", "one missing device still adds the overflow button",
           __LINE__);

    facts.bluetooth_available = true;
    facts.volume = volume_pending(4);
    const BarRow pending = build_bar_row(facts);
    expect(find_id(pending.right, "volume") != nullptr, "volume stays while audio is still being read", __LINE__);
    expect(find_id(pending.right, "more") == nullptr, "a pending volume reading is not absent hardware", __LINE__);
}

void check_station_row()
{
    const std::string screens =
        "{\"outputs\":["
        "{\"name\":\"Virtual-2\",\"primary\":false,\"mode\":\"1280x800\"},"
        "{\"name\":\"Virtual-1\",\"primary\":true,\"mode\":\"1280x800\"}"
        "],\"mode\":\"separate\"}";
    const DeskPlace first = desk_place_for_screen(screens, "Virtual-1");
    expect_int(first.base, 1, "the primary screen owns station 1", __LINE__);
    expect_int(first.count, 10, "separate lists ten workspaces on the first screen", __LINE__);
    const DeskPlace second = desk_place_for_screen(screens, "Virtual-2");
    expect_int(second.base, 11, "the next screen starts at 11", __LINE__);
    expect_int(second.count, 10, "the next screen lists ten workspaces", __LINE__);
    const std::string listed =
        "{\"outputs\":["
        "{\"name\":\"Virtual-2\",\"primary\":false,\"mode\":\"1280x800\"},"
        "{\"name\":\"Virtual-1\",\"primary\":true,\"mode\":\"1280x800\"}"
        "],\"mode\":\"single\",\"split\":[12,8]}";
    const DeskPlace list_first = desk_place_for_screen(listed, "Virtual-1");
    expect_int(list_first.base, 1, "single starts the primary screen at 1", __LINE__);
    expect_int(list_first.count, 12, "single keeps that screen's split count", __LINE__);
    const DeskPlace list_second = desk_place_for_screen(listed, "Virtual-2");
    expect_int(list_second.base, 13, "single continues after the first screen's count", __LINE__);
    expect_int(list_second.count, 8, "single gives the rest to the next screen", __LINE__);

    BarFacts facts;
    facts.theme = default_theme(1);
    facts.i3.available = true;
    facts.i3.mode = "default";
    facts.screen = "HDMI-1";
    facts.desk_mode = "separate";
    facts.desk_base = 11;
    facts.desk_count = 3;
    I3Workspace current;
    current.name = "11";
    current.output = "HDMI-1";
    current.index = 11;
    current.visible = true;
    current.focused = true;
    current.occupied = true;
    facts.i3.workspaces.push_back(current);
    const BarRow row = build_bar_row(facts);
    const std::vector<std::string> numbers = texts_of(row.left, "workspace");
    expect(numbers == std::vector<std::string>{"1", "2", "3"}, "separate shows every station", __LINE__);
    expect_int(row.left[1].workspace_index, 11, "station 1 on the second screen is workspace 11", __LINE__);
    expect_str(row.left[1].background, "#89b4fa", "the station this screen is showing is marked", __LINE__);
    expect_int(row.left[2].workspace_index, 12, "station 2 is workspace 12", __LINE__);
    expect(row.left[2].background.empty(), "an unopened station stays plain", __LINE__);
    facts.desk_mode = "single";
    const BarRow global = build_bar_row(facts);
    const std::vector<std::string> global_numbers = texts_of(global.left, "workspace");
    expect(global_numbers == std::vector<std::string>{"11", "12", "13"},
           "single shows the workspace numbers", __LINE__);
}

void check_second_screen()
{
    BarFacts facts;
    facts.theme = default_theme(1);
    facts.i3.seq = 2;
    facts.i3.available = true;
    facts.i3.mode = "default";
    const std::string payload =
        "["
        "{\"num\":1,\"name\":\"1\",\"focused\":false,\"visible\":true,\"urgent\":false,\"output\":\"eDP-1\"},"
        "{\"num\":11,\"name\":\"11\",\"focused\":true,\"visible\":true,\"urgent\":false,\"output\":\"HDMI-1\"}"
        "]";
    std::vector<I3Workspace> workspaces;
    expect(i3_parse_workspaces(payload, &workspaces), "parse two screens", __LINE__);
    for (I3Workspace &workspace : workspaces) {
        if (workspace.visible && !workspace.focused)
            workspace.occupied = true;
    }
    facts.i3.workspaces = workspaces;
    const std::string i3_text = i3_json(facts.i3);
    expect(i3_text.find("output") == std::string::npos, "second screen snapshot omits output", __LINE__);
    expect(i3_text.find("HDMI") == std::string::npos, "second screen snapshot omits the output name", __LINE__);
    const BarRow row = build_bar_row(facts);
    const std::vector<std::string> numbers = texts_of(row.left, "workspace");
    expect(numbers == std::vector<std::string>{"1"}, "a second screen shows only its own workspace", __LINE__);
    facts.screen = "eDP-1";
    const BarRow pinned = build_bar_row(facts);
    const std::vector<std::string> pinned_names = texts_of(pinned.left, "workspace");
    expect(pinned_names == std::vector<std::string>{"1"}, "a bar pinned to the first screen stays there",
           __LINE__);
    if (pinned.left.size() > 1) {
        expect_str(pinned.left[1].workspace_name, "1", "the pinned bar names workspace 1", __LINE__);
        expect_str(pinned.left[1].background, "#89b4fa",
                   "a visible workspace on the other screen uses the row accent", __LINE__);
    }
    expect(row.left.size() > 1, "the focused workspace is on the bar", __LINE__);
    if (row.left.size() > 1) {
        expect_str(row.left[1].text, "1", "workspace 11 reads as 1", __LINE__);
        expect_str(row.left[1].workspace_name, "11", "the chip still names workspace 11", __LINE__);
        expect_int(row.left[1].workspace_index, 11, "the chip keeps workspace 11", __LINE__);
    }
    facts.screen.clear();
    facts.desk_mode = "separate";
    const BarRow each_mode = build_bar_row(facts);
    if (each_mode.left.size() > 1)
        expect_str(each_mode.left[1].text, "1", "separate keeps the station digit", __LINE__);
    facts.desk_mode = "single";
    const BarRow listed = build_bar_row(facts);
    expect(listed.left.size() > 1, "single still shows the focused workspace", __LINE__);
    if (listed.left.size() > 1) {
        expect_str(listed.left[1].text, "11", "single prints workspace 11", __LINE__);
        expect_int(listed.left[1].workspace_index, 11, "single keeps the i3 number", __LINE__);
    }
    expect_str(desk_mode_from_screens("{\"outputs\":[]}"), "separate",
               "a snapshot without a mode is separate", __LINE__);
    expect_str(desk_mode_from_screens("{\"outputs\":[],\"mode\":\"nope\"}"), "separate",
               "an unknown mode is separate", __LINE__);
    expect_str(desk_mode_from_screens(""), "separate", "an empty snapshot is separate", __LINE__);
    expect_str(desk_mode_from_screens("{\"mode\":\"together\"}"), "separate",
               "together reads as separate", __LINE__);
    expect_str(desk_mode_from_screens("{\"mode\":\"each\"}"), "separate",
               "each screen reads as separate", __LINE__);
    expect_str(desk_mode_from_screens("{\"mode\":\"list\",\"counts\":{}}"), "single",
               "one list reads as single", __LINE__);
    expect_str(desk_mode_from_screens("{\"mode\":\"separate\"}"), "separate",
               "separate is read from the snapshot", __LINE__);
    expect_str(desk_mode_from_screens("{\"mode\":\"single\"}"), "single",
               "single is read from the snapshot", __LINE__);
    expect(bar_takes_session_signal("", "HDMI-1", false), "an empty pin takes the signal", __LINE__);
    expect(bar_takes_session_signal("HDMI-1", "HDMI-1", false),
           "the focused screen takes the signal", __LINE__);
    expect(bar_takes_session_signal("eDP-1", "", true),
           "the primary holder takes the signal when no screen is focused", __LINE__);
    expect(!bar_takes_session_signal("eDP-1", "", false),
           "another screen leaves the signal when no screen is focused", __LINE__);
    expect(!bar_takes_session_signal("eDP-1", "HDMI-1", true),
           "a screen that is not focused leaves the signal", __LINE__);

    I3Workspace one;
    one.index = 1;
    one.output = "Virtual-1";
    one.focused = true;
    one.visible = true;
    I3Workspace two;
    two.index = 2;
    two.output = "Virtual-2";
    two.visible = true;
    I3Workspace fifteen;
    fifteen.index = 15;
    fifteen.output = "Virtual-3";
    fifteen.visible = true;
    const std::vector<I3Workspace> showing = {one, two, fifteen};
    expect_int(desk_showing_index("Virtual-1", showing), 1,
               "the focused screen selects the focused workspace", __LINE__);
    expect_int(desk_showing_index("Virtual-2", showing), 2,
               "another screen selects the workspace it is showing", __LINE__);
    expect_int(desk_showing_index("", showing), 1, "an empty pin selects the focused workspace", __LINE__);
    expect_int(desk_showing_index("Virtual-9", showing), 0, "a screen with no workspace selects none",
               __LINE__);
}

void check_screen_workspaces()
{
    expect_str(canonical_desk_mode("each"), "separate", "each reads as separate", __LINE__);
    expect_str(canonical_desk_mode("list"), "single", "list reads as single", __LINE__);
    expect_str(chip_label(3, ""), "3", "a number with no name", __LINE__);
    expect_str(chip_label(3, "Mail"), "3 Mail", "the name follows the number", __LINE__);

    const std::string screens =
        "{\"outputs\":["
        "{\"name\":\"eDP-1\",\"primary\":false},"
        "{\"name\":\"HDMI-1\",\"primary\":true}"
        "],\"mode\":\"separate\"}";
    const DeskPlace hdmi = desk_place_for_screen(screens, "HDMI-1");
    expect_int(hdmi.base, 1, "the primary screen starts at 1", __LINE__);
    expect_int(hdmi.count, 10, "separate lists ten workspaces on the first screen", __LINE__);
    const DeskPlace edp = desk_place_for_screen(screens, "eDP-1");
    expect_int(edp.base, 11, "the next screen starts at 11", __LINE__);
    expect_int(edp.count, 10, "the next screen also lists ten", __LINE__);

    const std::string single_screens =
        "{\"outputs\":["
        "{\"name\":\"eDP-1\",\"primary\":false},"
        "{\"name\":\"HDMI-1\",\"primary\":true}"
        "],\"mode\":\"single\",\"split\":[12,8]}";
    const DeskPlace single_hdmi = desk_place_for_screen(single_screens, "HDMI-1");
    expect_int(single_hdmi.base, 1, "single starts the primary screen at 1", __LINE__);
    expect_int(single_hdmi.count, 12, "the primary screen owns the first split count", __LINE__);
    const DeskPlace single_edp = desk_place_for_screen(single_screens, "eDP-1");
    expect_int(single_edp.base, 13, "the next screen starts after that count", __LINE__);
    expect_int(single_edp.count, 8, "the next screen owns the rest", __LINE__);

    const std::string off_screens =
        "{\"outputs\":["
        "{\"name\":\"eDP-1\",\"primary\":true,\"enabled\":false},"
        "{\"name\":\"HDMI-1\",\"primary\":false,\"enabled\":true}"
        "],\"mode\":\"separate\",\"split\":[10]}";
    const DeskPlace on_screen = desk_place_for_screen(off_screens, "HDMI-1");
    expect_int(on_screen.base, 1, "one on screen starts at 1 when the primary is off", __LINE__);
    expect_int(on_screen.count, 10, "one on screen plus one listed off screen yields pool 10", __LINE__);

    const std::string mirror_screens =
        "{\"outputs\":["
        "{\"name\":\"Virtual-1\",\"primary\":true,\"enabled\":true,\"width\":1280,\"height\":800,\"x\":0,\"y\":0},"
        "{\"name\":\"Virtual-2\",\"primary\":false,\"enabled\":true,\"width\":1280,\"height\":800,\"x\":0,\"y\":0},"
        "{\"name\":\"Virtual-3\",\"primary\":false,\"enabled\":true,\"width\":1280,\"height\":800,\"x\":0,\"y\":0}"
        "],\"mode\":\"separate\",\"split\":[7,4,9]}";
    const DeskPlace mirror_primary = desk_place_for_screen(mirror_screens, "Virtual-1");
    expect_int(mirror_primary.base, 1, "a mirrored primary still starts at 1", __LINE__);
    expect_int(mirror_primary.count, 10, "mirrored screens share one pool of 10", __LINE__);
    const DeskPlace mirror_clone = desk_place_for_screen(mirror_screens, "Virtual-2");
    expect_int(mirror_clone.base, 1, "a mirrored clone shares the kept screen's workspace group", __LINE__);
    expect_int(mirror_clone.count, 10, "a mirrored clone keeps the shared pool of 10", __LINE__);

    expect_str(mix_hex("#cdd6f4", "#1e1e2e", 55), "#6d7187", "empty text is slightly dimmed", __LINE__);
    expect_str(mix_hex("#89b4fa", "#1e1e2e", 30), "#6987bd", "an empty highlight is a quieter accent",
               __LINE__);

    BarFacts facts;
    facts.theme = default_theme(1);
    facts.i3.available = true;
    facts.i3.mode = "default";
    facts.screen = "eDP-1";
    facts.desk_mode = "separate";
    facts.desk_base = 11;
    facts.desk_count = 10;
    facts.desk_names[13] = "Mail";
    I3Workspace showing;
    showing.name = "13";
    showing.output = "eDP-1";
    showing.index = 13;
    showing.visible = true;
    showing.occupied = true;
    facts.i3.workspaces.push_back(showing);
    const BarRow row = build_bar_row(facts);
    const std::vector<std::string> numbers = texts_of(row.left, "workspace");
    expect(numbers == std::vector<std::string>{"1", "2", "3 Mail", "4", "5", "6", "7", "8", "9", "10"},
           "separate paints ten stations and keeps workspace 13's name on chip 3", __LINE__);

    BarFacts grouped = facts;
    grouped.desk_base = 8;
    grouped.desk_count = 7;
    grouped.desk_names[13].clear();
    grouped.i3.workspaces.clear();
    const BarRow group = build_bar_row(grouped);
    const std::vector<std::string> group_numbers = texts_of(group.left, "workspace");
    expect(group_numbers == std::vector<std::string>{"1", "2", "3", "4", "5", "6", "7"},
           "a middle screen labels its own 1 through 7", __LINE__);
    expect_int(group.left[1].workspace_index, 8, "that screen's chip 1 is workspace 8", __LINE__);
    expect_int(group.left[7].workspace_index, 14, "that screen's chip 7 is workspace 14", __LINE__);
    expect_str(row.left[3].text, "3 Mail", "chip 3 is the named station", __LINE__);
    expect_int(row.left[3].workspace_index, 13, "chip 3 is workspace 13", __LINE__);
    expect_str(row.left[3].background, "#89b4fa", "an occupied visible chip keeps the accent", __LINE__);
    expect_str(row.left[1].text, "1", "chip 1 is station 1", __LINE__);
    expect_int(row.left[1].workspace_index, 11, "chip 1 is workspace 11", __LINE__);
    expect_str(row.left[1].text_color, "#6d7187", "a chip whose workspace is not occupied is dimmed",
               __LINE__);

    BarFacts quiet = facts;
    quiet.i3.workspaces[0].occupied = false;
    const BarRow empty_show = build_bar_row(quiet);
    expect_str(empty_show.left[3].background, "#6987bd", "a visible empty chip uses a quieter accent",
               __LINE__);

    BarFacts held = facts;
    held.i3.workspaces.clear();
    I3Workspace busy;
    busy.name = "11";
    busy.output = "eDP-1";
    busy.index = 11;
    busy.occupied = true;
    held.i3.workspaces.push_back(busy);
    const BarRow occupied = build_bar_row(held);
    expect_str(occupied.left[1].text_color, "#cdd6f4", "an occupied chip keeps the text color", __LINE__);

    BarFacts alarm_facts = facts;
    alarm_facts.i3.workspaces.clear();
    I3Workspace alarm;
    alarm.name = "12";
    alarm.output = "eDP-1";
    alarm.index = 12;
    alarm.urgent = true;
    alarm_facts.i3.workspaces.push_back(alarm);
    const BarRow urgent = build_bar_row(alarm_facts);
    expect_str(urgent.left[2].background, "#f38ba8", "an urgent empty chip keeps the urgent color", __LINE__);

    BarFacts one;
    one.theme = default_theme(1);
    one.i3.available = true;
    one.i3.mode = "default";
    one.screen = "HDMI-1";
    one.desk_mode = "single";
    one.desk_base = 1;
    one.desk_count = 5;
    const BarRow slice = build_bar_row(one);
    const std::vector<std::string> slice_numbers = texts_of(slice.left, "workspace");
    expect(slice_numbers == std::vector<std::string>{"1", "2", "3", "4", "5"},
           "single paints that screen's numbers only", __LINE__);
    one.desk_names[3] = "Mail";
    const BarRow named = build_bar_row(one);
    expect_str(named.left[3].text, "3 Mail", "single uses the same name for number 3", __LINE__);
    expect_int(named.left[3].workspace_index, 3, "single chip 3 is workspace 3", __LINE__);

    std::vector<I3Workspace> marked(3);
    marked[0].index = 1;
    marked[1].index = 2;
    marked[1].occupied = true;
    marked[2].index = 3;
    const std::string tree =
        "{\"nodes\":["
        "{\"type\":\"workspace\",\"num\":1,\"nodes\":[{\"type\":\"con\",\"nodes\":[{\"window\":5}]}]},"
        "{\"type\":\"workspace\",\"num\":2,\"nodes\":[{\"window\":null}]}"
        "]}";
    i3_mark_occupied(tree, &marked);
    expect(marked[0].occupied, "a workspace with a window is occupied", __LINE__);
    expect(!marked[1].occupied, "a workspace with no window is empty", __LINE__);
    expect(!marked[2].occupied, "a workspace i3 has not created stays empty", __LINE__);

    I3Workspace floating;
    floating.index = 4;
    std::vector<I3Workspace> floats{floating};
    i3_mark_occupied(
        "{\"nodes\":[{\"type\":\"workspace\",\"num\":4,\"floating_nodes\":[{\"window\":8}]}]}", &floats);
    expect(floats[0].occupied, "a floating window occupies the workspace", __LINE__);
}

void check_desk_edit()
{
    expect(equal_split(1) == std::vector<int>({10}), "one screen gets ten workspaces", __LINE__);
    expect(equal_split(2) == std::vector<int>({10, 10}), "two screens share twenty", __LINE__);
    expect(equal_split(3) == std::vector<int>({7, 7, 6}), "three screens divide twenty", __LINE__);
    expect(equal_split(10).size() == 10 && equal_split(10)[0] == 2 && equal_split(10)[9] == 2,
           "ten screens each get two", __LINE__);
    expect(equal_split(21).size() == 21 && equal_split(21)[0] == 1 && equal_split(21)[19] == 1
               && equal_split(21)[20] == 0,
           "a screen past twenty gets none", __LINE__);
    expect(shift_divider({5, 4}, 0, 9) == std::vector<int>({8, 1}),
           "a divider cannot empty a monitor", __LINE__);
    expect(shift_divider({3, 3, 3}, 0, 4) == std::vector<int>({4, 2, 3}),
           "the other divider stays put", __LINE__);
    expect(gesture_enters_edit(2, 400, false, true), "a double-click within 400ms", __LINE__);
    expect(!gesture_enters_edit(2, 401, false, true), "a later second click is a normal click", __LINE__);
    expect(gesture_enters_edit(1, 500, false, true), "a hold of 500ms", __LINE__);
    expect(!gesture_enters_edit(1, 500, true, true), "a drag is not a long-press", __LINE__);
    expect(workspace_press_result(false, true) == WorkspacePress::Edit,
           "opening edit mode does not show the workspace", __LINE__);
    expect(workspace_press_result(true, false) == WorkspacePress::Naming,
           "a click while editing selects a name", __LINE__);
    const std::vector<std::string> named = workspace_name_argv(3, "Mail");
    expect(named.size() == 4 && named[2] == "3" && named[3] == "Mail", "a name spawns up-desk name", __LINE__);
    const std::vector<std::string> other = workspace_name_argv(12, "Code");
    expect(other.size() == 4 && other[2] == "12" && other[3] == "Code",
           "the other screen's chip 2 is workspace 12", __LINE__);
    const std::vector<std::string> ten = workspace_name_argv(10, "Ten");
    expect(ten.size() == 4 && ten[2] == "10" && ten[3] == "Ten", "workspace 10 keeps its name", __LINE__);
    expect(workspace_name_argv(21, "Code").empty(), "workspace 21 is not a name", __LINE__);
    expect(workspace_name_argv(3, "Mail/Box").empty(), "a slash is not a name", __LINE__);
    const std::vector<std::string> cleared = workspace_name_argv(3, "   ");
    expect(cleared.size() == 3 && cleared[2] == "3", "empty text omits the name", __LINE__);
    const std::vector<std::string> split = workspace_split_argv({12, 8});
    expect(split.size() == 4 && split[2] == "12" && split[3] == "8", "a split of twenty spawns up-desk split",
           __LINE__);
    expect(workspace_split_argv({6, 3}).empty(), "a split of nine is not the pool", __LINE__);
    expect(workspace_split_argv({9, 0}).empty(), "an empty group does not spawn", __LINE__);

    BarFacts facts;
    facts.theme = default_theme(1);
    facts.i3.available = true;
    facts.i3.mode = "default";
    facts.screen = "HDMI-1";
    facts.desk_mode = "single";
    facts.desk_editing = true;
    facts.desk_split = {10, 10};
    facts.desk_base = 1;
    facts.desk_count = 5;
    facts.desk_names[3] = "Mail";
    const BarRow editing = build_bar_row(facts);
    const std::vector<std::string> numbers = texts_of(editing.left, "workspace");
    std::vector<std::string> every;
    for (int n = 1; n <= 20; ++n)
        every.push_back(n == 3 ? "3 Mail" : std::to_string(n));
    expect(numbers == every, "single edit mode paints all twenty numbers", __LINE__);
    int divider_at = -1;
    int divider_index = -1;
    int seen = 0;
    int dividers = 0;
    for (const ModuleView &module : editing.left) {
        if (module.id == "workspace")
            ++seen;
        if (module.id == "desk-divider") {
            ++dividers;
            divider_at = seen;
            divider_index = module.workspace_index;
        }
    }
    expect_int(dividers, 1, "single edit mode paints one divider for two groups", __LINE__);
    expect_int(divider_at, 10, "the divider sits between 10 and 11", __LINE__);
    expect_int(divider_index, 0, "the first divider is index 0", __LINE__);
    expect(editing.right.empty(), "edit mode hides the status chips", __LINE__);

    facts.desk_mode = "separate";
    facts.desk_editing = true;
    facts.desk_base = 11;
    facts.desk_count = 10;
    facts.desk_split = {10, 10};
    facts.desk_names[13] = "Code";
    const BarRow separate = build_bar_row(facts);
    const std::vector<std::string> own = texts_of(separate.left, "workspace");
    std::vector<std::string> local;
    for (int n = 1; n <= 10; ++n)
        local.push_back(n == 3 ? "3 Mail" : std::to_string(n));
    for (int n = 1; n <= 10; ++n)
        local.push_back(n == 3 ? "3 Code" : std::to_string(n));
    expect(own == local, "separate edit mode paints every group from 1", __LINE__);
    int separate_dividers = 0;
    int separate_at = -1;
    int separate_seen = 0;
    for (const ModuleView &module : separate.left) {
        if (module.id == "workspace")
            ++separate_seen;
        if (module.id == "desk-divider") {
            ++separate_dividers;
            separate_at = separate_seen;
        }
    }
    expect_int(separate_dividers, 1, "separate edit mode paints one divider for two groups", __LINE__);
    expect_int(separate_at, 10, "the separate divider sits between the two groups", __LINE__);
    expect(separate.right.empty(), "separate edit mode hides the status chips", __LINE__);

    facts.desk_split = {7, 5, 8};
    facts.desk_names[13].clear();
    const BarRow before = build_bar_row(facts);
    const std::vector<std::string> before_labels = texts_of(before.left, "workspace");
    expect(before_labels.size() == 20 && before_labels[6] == "7" && before_labels[7] == "1"
               && before_labels[11] == "5" && before_labels[12] == "1",
           "separate edit starts each group at 1", __LINE__);
    facts.desk_split = {6, 6, 8};
    const BarRow after = build_bar_row(facts);
    const std::vector<std::string> after_labels = texts_of(after.left, "workspace");
    expect(after_labels.size() == 20 && after_labels[5] == "6" && after_labels[6] == "1"
               && after_labels[11] == "6" && after_labels[12] == "1",
           "moving a separate divider renumbers each group from 1", __LINE__);
    facts.desk_mode = "single";
    facts.desk_split = {7, 5, 8};
    const std::vector<std::string> single_before = texts_of(build_bar_row(facts).left, "workspace");
    facts.desk_split = {6, 6, 8};
    const std::vector<std::string> single_after = texts_of(build_bar_row(facts).left, "workspace");
    expect(single_before.size() == 20 && single_after.size() == 20 && single_before[6] == "7"
               && single_after[6] == "7" && single_after[7] == "8",
           "moving a single divider leaves the true numbers unchanged", __LINE__);
    expect_int(desk_group_number("separate", {7, 5, 8}, 7), 7,
               "workspace 7 is chip 7 of the first separate group", __LINE__);
    expect_int(desk_group_number("separate", {6, 6, 8}, 7), 1,
               "after the first divider moves, workspace 7 is chip 1 of the next group", __LINE__);
    expect_int(desk_group_number("single", {6, 6, 8}, 7), 7,
               "single keeps the true number after the divider moves", __LINE__);
    facts.desk_editing = false;
    const BarRow restored = build_bar_row(facts);
    expect(find_id(restored.right, "cpu") != nullptr, "leaving edit mode brings the status chips back", __LINE__);
}

void check_desk_name_enter()
{
    DeskNameDraft draft;
    desk_name_select(&draft, 3, "Mail");
    expect_int(draft.station, 3, "selecting station 3 keeps that station", __LINE__);
    expect_str(draft.text, "Mail", "selecting station 3 when the saved name is Mail keeps Mail", __LINE__);
    expect_str(chip_label(draft.station, draft.text), "3 Mail", "the selected chip still shows 3 Mail",
               __LINE__);

    const std::string kept = desk_name_enter(&draft);
    expect_str(kept, "Mail", "Enter with that draft does not clear the name", __LINE__);
    expect_str(draft.text, "Mail", "Enter leaves the trimmed name on the chip", __LINE__);
    const std::vector<std::string> saved = workspace_name_argv(draft.station, kept);
    expect(saved.size() == 4 && saved[2] == "3" && saved[3] == "Mail",
           "Enter with the seeded name saves Mail again", __LINE__);

    draft.text.clear();
    const std::string cleared = desk_name_enter(&draft);
    expect_str(cleared, "", "Enter after the draft was emptied does clear it", __LINE__);
    expect_str(draft.text, "", "an emptied draft stays empty after Enter", __LINE__);
    const std::vector<std::string> wipe = workspace_name_argv(3, cleared);
    expect(wipe.size() == 3 && wipe[2] == "3", "Enter after an emptied draft clears the name", __LINE__);

    const DeskEnterAction held = desk_enter_action(true);
    expect(!held.save && !held.leave, "a held Enter does not save or leave", __LINE__);
    const DeskEnterAction pressed = desk_enter_action(false);
    expect(pressed.save && pressed.leave, "Enter saves the label and leaves edit mode", __LINE__);

    const DeskTabAction tab_held = desk_tab_action(true);
    expect(!tab_held.save && !tab_held.advance, "a held Tab does not save or move", __LINE__);
    const DeskTabAction tab = desk_tab_action(false);
    expect(tab.save && tab.advance, "Tab saves the label and focuses the next chip", __LINE__);
}

void check_separate_screen_names()
{
    BarFacts second;
    second.theme = default_theme(1);
    second.i3.available = true;
    second.i3.mode = "default";
    second.screen = "HDMI-1";
    second.desk_mode = "separate";
    second.desk_base = 11;
    second.desk_count = 9;
    second.desk_names[2] = "Mail";
    second.desk_names[12] = "Code";
    const std::vector<std::string> there = texts_of(build_bar_row(second).left, "workspace");
    expect(there.size() == 9 && there[1] == "2 Code",
           "the other screen's chip 2 keeps the name stored on workspace 12", __LINE__);

    BarFacts first = second;
    first.screen = "eDP-1";
    first.desk_base = 1;
    const std::vector<std::string> here = texts_of(build_bar_row(first).left, "workspace");
    expect(here.size() == 9 && here[1] == "2 Mail",
           "this screen's chip 2 keeps the name stored on workspace 2", __LINE__);

    std::string names[100];
    desk_names_from_screens("{\"names\":{\"2\":\"Mail\",\"12\":\"Code\"}}", names);
    expect_str(names[2], "Mail", "workspace 2 keeps Mail", __LINE__);
    expect_str(names[12], "Code", "workspace 12 keeps Code", __LINE__);
}

void check_desk_edit_owner()
{
    expect_str(desk_edit_owner("1\nVirtual-2\n"), "Virtual-2", "the second line names the keyboard owner",
               __LINE__);
    expect_str(desk_edit_owner("1\n"), "", "a bare editing flag has no owner", __LINE__);
    expect_str(desk_edit_owner("1"), "", "a missing second line has no owner", __LINE__);
}

void check_desk_chip_frame()
{
    expect(desk_chip_frame(false, false) == DeskChipFrame::None, "a normal chip has no edit mark", __LINE__);
    expect(desk_chip_frame(true, false) == DeskChipFrame::Editing,
           "edit mode marks a chip that is not being named", __LINE__);
    expect(desk_chip_frame(true, true) == DeskChipFrame::Naming,
           "the chip being named is an edit box", __LINE__);
    expect(desk_chip_frame(false, true) == DeskChipFrame::Naming,
           "naming wins before the other bars see the file", __LINE__);
}

bool mark_is(const DeskPaintRect &mark, int x, int y, int width, int height)
{
    return mark.x == x && mark.y == y && mark.width == width && mark.height == height;
}

void check_desk_chip_marks()
{
    expect(desk_caret_visible(0, 1000), "the caret starts visible", __LINE__);
    expect(!desk_caret_visible(500, 1000), "the caret hides halfway through the flash", __LINE__);
    expect(desk_caret_visible(1000, 1000), "the caret comes back after one flash", __LINE__);
    expect(desk_caret_visible(-20, 1000), "a clock step still starts the caret visible", __LINE__);
    expect_int(desk_chip_width(8, 7), 22, "a chip keeps one space on each side", __LINE__);
    expect_int(desk_chip_width(0, 7), 14, "an empty label still has one space on each side", __LINE__);
    expect(desk_chip_marks(DeskChipFrame::None, 10, 48, 32, 16).empty(),
           "a normal chip draws no edit mark", __LINE__);
    const std::vector<DeskPaintRect> line = desk_chip_marks(DeskChipFrame::Editing, 10, 48, 32, 16);
    expect(line.size() == 1 && mark_is(line[0], 10, 30, 48, 2), "edit mode underlines the bottom of the chip",
           __LINE__);
    const std::vector<DeskPaintRect> box = desk_chip_marks(DeskChipFrame::Naming, 10, 48, 32, 16);
    expect(box.size() == 5 && mark_is(box[0], 11, 1, 46, 2) && mark_is(box[1], 11, 29, 46, 2)
               && mark_is(box[2], 11, 1, 2, 30) && mark_is(box[3], 55, 1, 2, 30) && mark_is(box[4], 44, 6, 2, 20),
           "the named chip is an inset box with a caret after the text", __LINE__);
    const std::vector<DeskPaintRect> hidden = desk_chip_marks(DeskChipFrame::Naming, 10, 48, 32, 16, false);
    expect(hidden.size() == 4 && mark_is(hidden[0], 11, 1, 46, 2) && mark_is(hidden[1], 11, 29, 46, 2)
               && mark_is(hidden[2], 11, 1, 2, 30) && mark_is(hidden[3], 55, 1, 2, 30),
           "a blink hides the caret and keeps the box", __LINE__);
    const std::vector<DeskPaintRect> wide = desk_chip_marks(DeskChipFrame::Naming, 0, 20, 32, 40);
    expect(wide.size() == 5 && mark_is(wide[4], 16, 6, 2, 20),
           "a caret stays inside a chip whose text is wider than the chip", __LINE__);
    expect_str(desk_mark_color(false, "#89b4fa", "#1e1e2e"), "#89b4fa",
               "an empty chip marks itself in the accent", __LINE__);
    expect_str(desk_mark_color(true, "#89b4fa", "#1e1e2e"), "#1e1e2e",
               "a filled chip marks itself in the bar background", __LINE__);
}

void check_desk_pointer()
{
    expect(desk_pointer("workspace", false) == DeskPointer::Arrow, "a workspace chip keeps the arrow", __LINE__);
    expect(desk_pointer("", false) == DeskPointer::Arrow, "empty bar space keeps the arrow", __LINE__);
    expect(desk_pointer("desk-divider", false) == DeskPointer::Split,
           "the divider offers a horizontal drag", __LINE__);
    expect(desk_pointer("", true) == DeskPointer::Split,
           "dragging keeps the drag cursor after the pointer leaves the line", __LINE__);
}

void check_next_desk_chip()
{
    ModuleView eleven;
    eleven.id = "workspace";
    eleven.workspace_index = 11;
    ModuleView twelve;
    twelve.id = "workspace";
    twelve.workspace_index = 12;
    ModuleView thirteen;
    thirteen.id = "workspace";
    thirteen.workspace_index = 13;
    const std::vector<ModuleView> screen{eleven, twelve, thirteen};
    expect_int(next_desk_workspace(screen, 12), 13, "next after 12 is 13", __LINE__);
    expect_int(next_desk_workspace(screen, 13), 11, "next after 13 is 11", __LINE__);
    expect_int(next_desk_workspace(screen, 11), 12, "next after 11 is 12", __LINE__);

    ModuleView five;
    five.id = "workspace";
    five.workspace_index = 5;
    ModuleView divider;
    divider.id = "desk-divider";
    divider.workspace_index = 0;
    ModuleView six;
    six.id = "workspace";
    six.workspace_index = 6;
    const std::vector<ModuleView> grouped{five, divider, six};
    expect_int(next_desk_workspace(grouped, 5), 6, "the divider is skipped", __LINE__);

    const std::vector<ModuleView> partial{eleven, twelve};
    expect_int(next_desk_workspace(partial, 99), 11, "a missing selection starts at the first workspace chip",
               __LINE__);
    expect_int(next_desk_workspace({}, 11), 0, "an empty row has no workspace chip", __LINE__);

    const std::vector<ModuleView> alone{twelve};
    expect_int(next_desk_workspace(alone, 12), 12, "one chip wraps to itself", __LINE__);
}

bool same_focus(const DeskFocus &focus, DeskFocusKind kind, int index)
{
    return focus.kind == kind && focus.index == index;
}

void check_desk_divider_focus()
{
    ModuleView five;
    five.id = "workspace";
    five.workspace_index = 5;
    ModuleView divider;
    divider.id = "desk-divider";
    divider.workspace_index = 0;
    ModuleView six;
    six.id = "workspace";
    six.workspace_index = 6;
    ModuleView second;
    second.id = "desk-divider";
    second.workspace_index = 1;
    ModuleView seven;
    seven.id = "workspace";
    seven.workspace_index = 7;
    const std::vector<ModuleView> grouped{five, divider, six, second, seven};

    DeskFocus chip;
    chip.kind = DeskFocusKind::Chip;
    chip.index = 5;
    const DeskFocus after_five = next_desk_focus(grouped, chip);
    expect(same_focus(after_five, DeskFocusKind::Divider, 0), "Tab from 5 lands on the first divider",
           __LINE__);

    DeskFocus first_line;
    first_line.kind = DeskFocusKind::Divider;
    first_line.index = 0;
    const DeskFocus after_line = next_desk_focus(grouped, first_line);
    expect(same_focus(after_line, DeskFocusKind::Chip, 6), "Tab from the first divider lands on 6", __LINE__);

    DeskFocus last;
    last.kind = DeskFocusKind::Chip;
    last.index = 7;
    const DeskFocus wrapped = next_desk_focus(grouped, last);
    expect(same_focus(wrapped, DeskFocusKind::Chip, 5), "Tab after the last chip wraps to 5", __LINE__);

    DeskFocus missing;
    const DeskFocus start = next_desk_focus(grouped, missing);
    expect(same_focus(start, DeskFocusKind::Chip, 5), "a missing selection starts at the first stop", __LINE__);

    const DeskFocus empty = next_desk_focus({}, chip);
    expect(same_focus(empty, DeskFocusKind::None, 0), "an empty row has no stop", __LINE__);

    ModuleView eleven;
    eleven.id = "workspace";
    eleven.workspace_index = 11;
    ModuleView twelve;
    twelve.id = "workspace";
    twelve.workspace_index = 12;
    const std::vector<ModuleView> separate{eleven, twelve};
    DeskFocus twelve_focus;
    twelve_focus.kind = DeskFocusKind::Chip;
    twelve_focus.index = 12;
    const DeskFocus separate_next = next_desk_focus(separate, twelve_focus);
    expect(same_focus(separate_next, DeskFocusKind::Chip, 11),
           "Separate Tab still wraps chips when there is no divider", __LINE__);

    const std::vector<int> counts = desk_split_from_row(grouped);
    expect(counts == std::vector<int>({1, 1, 1}), "the painted groups are the split the arrows move",
           __LINE__);
    expect_int(desk_divider_nudge({7, 5, 8}, 0, -1), 6, "Left moves the first divider one workspace left",
               __LINE__);
    expect_int(desk_divider_nudge({7, 5, 8}, 0, 1), 8, "Right moves the first divider one workspace right",
               __LINE__);
    expect_int(desk_divider_nudge({7, 5, 8}, 1, -1), 4, "Left moves the second divider one workspace left",
               __LINE__);
    expect_int(desk_divider_nudge({1, 5, 8}, 0, -1), 1, "Left stops when the left group is already 1",
               __LINE__);
    expect_int(desk_divider_nudge({7, 1, 8}, 1, -1), 1, "Left stops when the group left of the second divider is 1",
               __LINE__);
    expect_int(desk_divider_nudge({7, 5, 1}, 1, 1), 5, "Right stops when the right group is already 1",
               __LINE__);
    expect_int(desk_divider_nudge({7, 5, 8}, 3, -1), 0, "a missing divider does not move", __LINE__);
}

void check_displays_name_card()
{
    expect(displays_name_card(true, true), "an open sheet names a screen that is on", __LINE__);
    expect(!displays_name_card(true, false), "an open sheet leaves a screen that is off unnamed", __LINE__);
    expect(!displays_name_card(false, true), "a closed sheet shows no name card", __LINE__);
    expect(displays_sheet_open("pid=4242\n", true), "a live owner keeps the Displays sheet open", __LINE__);
    expect(!displays_sheet_open("pid=4242\n", false),
           "a dead owner closes the Displays sheet even if the flag remains", __LINE__);
    expect(!displays_sheet_open("1\n", true), "a leftover flag with no owner pid does not keep the sheet open",
           __LINE__);
    expect(!displays_sheet_open("", true), "a missing flag keeps the Displays sheet closed", __LINE__);
}

void check_cached_file_text()
{
    const std::string path = "/tmp/upquick-cache-" + std::to_string(::getpid());
    {
        std::ofstream output(path);
        output << "one";
    }
    FileTextCache cache;
    expect(cached_file_text(path, &cache, 0) == "one", "the first read returns the file", __LINE__);
    expect(cache.reads == 1, "the first read counts one content read", __LINE__);
    expect(cached_file_text(path, &cache, 0) == "one", "an unchanged file returns the remembered text", __LINE__);
    expect(cache.reads == 1, "an unchanged file is not read again", __LINE__);
    {
        std::ofstream output(path);
        output << "two";
    }
    expect(cached_file_text(path, &cache, 0) == "two", "a rewritten file is read again", __LINE__);
    expect(cache.reads == 2, "a rewritten file counts a second content read", __LINE__);
    ::unlink(path.c_str());
    expect(cached_file_text(path, &cache, 0).empty(), "a missing file reads as empty", __LINE__);
}

void check_plugin_order_cache()
{
    const std::string dir = "/tmp/upquick-order-cache-" + std::to_string(::getpid());
    ::mkdir(dir.c_str(), 0700);
    ::mkdir((dir + "/upquick").c_str(), 0700);
    const char *saved = std::getenv("XDG_CONFIG_HOME");
    const std::string previous = saved == nullptr ? std::string() : saved;
    const bool had = saved != nullptr;
    setenv("XDG_CONFIG_HOME", dir.c_str(), 1);
    {
        std::ofstream output(dir + "/upquick/bar-order");
        output << "date\n";
    }
    const std::vector<std::string> first = load_plugin_order();
    expect(!first.empty() && first.front() == "date", "the cached order starts with the file", __LINE__);
    {
        std::ofstream output(dir + "/upquick/bar-order");
        output << "weather\n";
    }
    const std::vector<std::string> second = load_plugin_order();
    expect(!second.empty() && second.front() == "weather", "a rewritten order file is read again", __LINE__);
    if (had)
        setenv("XDG_CONFIG_HOME", previous.c_str(), 1);
    else
        unsetenv("XDG_CONFIG_HOME");
    ::unlink((dir + "/upquick/bar-order").c_str());
    ::rmdir((dir + "/upquick").c_str());
    ::rmdir(dir.c_str());
}

void check_menu_outside_press()
{
    expect(menu_outside_press(1, 2, 1, 10, 10, 480, 320), "a press on another window closes the menu", __LINE__);
    expect(!menu_outside_press(1, 1, 1, 40, 50, 480, 320), "a press inside the menu stays on the menu", __LINE__);
    expect(menu_outside_press(1, 1, 1, -4, 10, 480, 320), "a grabbed press outside the menu closes it", __LINE__);
    expect(menu_outside_press(1, 1, 1, 480, 10, 480, 320), "a grabbed press past the right edge closes the menu", __LINE__);
    expect(!menu_outside_press(4, 1, 1, -4, 10, 480, 320), "wheel up outside does not close the menu", __LINE__);
    expect(!menu_outside_press(5, 2, 1, 10, 10, 480, 320), "wheel down outside does not close the menu", __LINE__);
}

} // namespace

int main()
{
    check_labels();
    check_battery();
    check_volume();
    check_commands();
    check_spawn_failure();
    check_clicks();
    check_press();
    check_window();
    check_row();
    check_station_row();
    check_second_screen();
    check_screen_workspaces();
    check_desk_edit();
    check_separate_screen_names();
    check_desk_name_enter();
    check_desk_edit_owner();
    check_desk_chip_frame();
    check_desk_chip_marks();
    check_desk_pointer();
    check_next_desk_chip();
    check_desk_divider_focus();
    check_absent_hardware();
    check_displays_name_card();
    check_menu_outside_press();
    check_cached_file_text();
    check_plugin_order_cache();
    if (g_failures != 0) {
        std::fprintf(stderr, "upquick: row_test %d failed\n", g_failures);
        return 1;
    }
    std::printf("upquick: row_test ok\n");
    return 0;
}
