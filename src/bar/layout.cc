#include "bar/layout.h"

#include "data/json.h"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

namespace {

ModuleView plain(const std::string &id, const char *icon, const std::string &text,
                 const std::string &icon_color, const std::string &text_color)
{
    ModuleView module;
    module.id = id;
    if (icon != nullptr)
        module.icon = icon;
    module.text = text;
    module.icon_color = icon_color;
    module.text_color = text_color;
    return module;
}

bool card_slot(const std::string &id)
{
    return id == "date" || id == "volume" || id == "weather" || id == "world-clock" || id == "battery"
        || id == "monitors" || id == "bluetooth" || id == "more";
}

bool hardware_chip(const std::string &id)
{
    return id == "battery" || id == "bluetooth" || id == "monitors" || id == "volume";
}

bool hardware_present(const std::string &id, const BarFacts &facts)
{
    if (id == "battery")
        return facts.battery.available;
    if (id == "bluetooth")
        return facts.bluetooth_available;
    if (id == "monitors")
        return facts.monitors_available;
    if (id == "volume")
        return facts.volume.available || facts.volume.reason == "pending";
    return true;
}

bool bar_item(const std::string &id)
{
    return card_slot(id) || id == "cpu" || id == "memory" || id == "filesystem" || id == "network";
}

std::string trim_copy(const std::string &text)
{
    std::size_t start = 0;
    while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start])) != 0)
        ++start;
    std::size_t end = text.size();
    while (end > start && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0)
        --end;
    return text.substr(start, end - start);
}

bool listed_id(const std::vector<std::string> &ids, const std::string &id)
{
    for (const std::string &entry : ids) {
        if (entry == id)
            return true;
    }
    return false;
}

ModuleView plugin_module(const std::string &id, const BarFacts &facts, const BarRow &row)
{
    if (id == "cpu")
        return plain("cpu", kIconCpu, cpu_label(facts.cpu), row.accent, row.foreground);
    if (id == "memory")
        return plain("memory", kIconMemory, memory_label(facts.memory), row.accent, row.foreground);
    if (id == "filesystem")
        return plain("filesystem", kIconDisk, disk_label(facts.disk), row.accent, row.foreground);
    if (id == "network") {
        const bool urgent = network_label_urgent(facts.network);
        return plain("network", kIconNetwork, network_label(facts.network), urgent ? row.urgent : row.accent,
                     urgent ? row.urgent : row.foreground);
    }
    if (id == "monitors")
        return plain("monitors", kIconMonitor, "Display", row.accent, row.foreground);
    if (id == "bluetooth")
        return plain("bluetooth", kIconBluetooth, "BT", row.accent, row.foreground);
    if (id == "volume") {
        const bool urgent = volume_label_urgent(facts.volume);
        return plain("volume", kIconVolume, volume_label(facts.volume), urgent ? row.urgent : row.accent,
                     urgent ? row.urgent : row.foreground);
    }
    if (id == "battery") {
        const bool urgent = battery_label_urgent(facts.battery);
        return plain("battery", kIconBattery, battery_label(facts.battery), row.accent,
                     urgent ? row.urgent : row.foreground);
    }
    if (id == "weather") {
        return plain("weather", nullptr, weather_label(facts.weather_available, facts.weather_text), "",
                     row.foreground);
    }
    if (id == "world-clock")
        return plain("world-clock", nullptr, kWorldLabel, "", row.foreground);
    return plain("date", kIconDate, date_label(facts.time), row.accent, row.foreground);
}

std::string read_order_file(const std::string &path)
{
    if (path.empty())
        return {};
    std::ifstream input(path);
    if (!input)
        return {};
    std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (text.size() > 4096)
        text.resize(4096);
    return text;
}

} // namespace

std::vector<std::string> builtin_plugin_order()
{
    return {"cpu", "memory", "filesystem", "network", "monitors", "bluetooth", "volume", "battery", "weather",
            "world-clock", "date"};
}

std::vector<std::string> parse_plugin_order(const std::string &text)
{
    std::vector<std::string> order;
    std::string line;
    for (std::size_t index = 0; index <= text.size(); ++index) {
        if (index != text.size() && text[index] != '\n') {
            if (text[index] != '\r')
                line.push_back(text[index]);
            continue;
        }
        std::string item = trim_copy(line);
        line.clear();
        if (item.empty() || item[0] == '#')
            continue;
        const std::size_t space = item.find_first_of(" \t");
        if (space != std::string::npos)
            item.resize(space);
        if (!bar_item(item) || listed_id(order, item))
            continue;
        order.push_back(item);
    }
    return order;
}

std::vector<std::string> resolve_plugin_order(const std::vector<std::string> &requested)
{
    std::vector<std::string> order;
    for (const std::string &id : requested) {
        if (!bar_item(id) || listed_id(order, id))
            continue;
        order.push_back(id);
    }
    for (const std::string &id : builtin_plugin_order()) {
        if (!listed_id(order, id))
            order.push_back(id);
    }
    return order;
}

std::vector<std::string> plugin_order_from_paths(const std::string &user_path, const std::string &system_path)
{
    const std::vector<std::string> user = parse_plugin_order(read_order_file(user_path));
    if (!user.empty())
        return resolve_plugin_order(user);
    const std::vector<std::string> system = parse_plugin_order(read_order_file(system_path));
    if (!system.empty())
        return resolve_plugin_order(system);
    return builtin_plugin_order();
}

std::vector<std::string> load_plugin_order()
{
    std::string user;
    const char *config = std::getenv("XDG_CONFIG_HOME");
    if (config != nullptr && config[0] != '\0')
        user = std::string(config) + "/upquick/bar-order";
    else if (const char *home = std::getenv("HOME"); home != nullptr && home[0] != '\0')
        user = std::string(home) + "/.config/upquick/bar-order";
    return plugin_order_from_paths(user, "/usr/local/share/upquick/bar-order");
}

std::string weather_label(bool available, const std::string &text)
{
    if (!available || text.empty())
        return kLabelUnavailable;
    return text;
}

namespace {

int count_in(const JsonValue *counts, const std::string &name)
{
    if (counts == nullptr || counts->type != JsonValue::Type::Object)
        return 10;
    const JsonValue *value = counts->find(name);
    if (value == nullptr || value->type != JsonValue::Type::Number)
        return 10;
    const int count = value->as_int(10);
    if (count < 1 || count > 10)
        return 10;
    return count;
}

} // namespace

DeskPlace desk_place_for_screen(const std::string &screens, const std::string &screen)
{
    DeskPlace place;
    if (screen.empty())
        return place;
    JsonValue root;
    if (!json_parse(screens, &root) || root.type != JsonValue::Type::Object)
        return place;
    const JsonValue *list = root.find("outputs");
    if (list == nullptr || list->type != JsonValue::Type::Array)
        return place;
    struct Output {
        std::string name;
        bool primary = false;
        int count = 10;
    };
    std::vector<Output> primary;
    std::vector<Output> rest;
    const JsonValue *counts = root.find("counts");
    for (const JsonValue &item : list->array) {
        if (item.type != JsonValue::Type::Object)
            continue;
        const JsonValue *name = item.find("name");
        if (name == nullptr || name->type != JsonValue::Type::String || name->text.empty())
            continue;
        Output output;
        output.name = name->text;
        output.count = count_in(counts, output.name);
        if (const JsonValue *flag = item.find("primary"))
            output.primary = flag->as_bool(false);
        if (output.primary)
            primary.push_back(std::move(output));
        else
            rest.push_back(std::move(output));
    }
    primary.insert(primary.end(), rest.begin(), rest.end());
    const std::string mode = desk_mode_from_screens(screens);
    int start = 1;
    for (int index = 0; index < static_cast<int>(primary.size()); ++index) {
        const Output &output = primary[static_cast<std::size_t>(index)];
        if (output.name == screen) {
            place.count = output.count;
            place.base = mode == "list" ? start : index * 10 + 1;
            return place;
        }
        if (mode == "list")
            start += output.count;
    }
    return place;
}

std::string desk_mode_from_screens(const std::string &screens)
{
    JsonValue root;
    if (!json_parse(screens, &root) || root.type != JsonValue::Type::Object)
        return "together";
    const JsonValue *mode = root.find("mode");
    if (mode == nullptr || mode->type != JsonValue::Type::String)
        return "together";
    if (mode->text == "together" || mode->text == "each" || mode->text == "list")
        return mode->text;
    return "together";
}

bool bar_takes_session_signal(const std::string &pin, const std::string &focused_output, bool holds_primary)
{
    if (pin.empty())
        return true;
    if (!focused_output.empty() && pin == focused_output)
        return true;
    if (focused_output.empty())
        return holds_primary;
    return false;
}

ClickResult module_click(const std::string &id)
{
    ClickResult result;
    if (id == "system-menu")
        result.id = "system-menu";
    else if (id == "cpu")
        result.id = "system-monitor";
    else if (id == "filesystem")
        result.id = "disk-usage";
    else if (id == "network")
        result.id = "wifi";
    else
        return result;
    result.command = true;
    return result;
}

PressResult module_press(const std::string &id, bool slot_loaded)
{
    PressResult result;
    if (slot_loaded && card_slot(id)) {
        result.kind = PressKind::Surface;
        result.id = id;
        return result;
    }
    if (id == "memory" || id == "battery") {
        result.kind = PressKind::Close;
        result.close = true;
        return result;
    }
    const ClickResult click = module_click(id);
    if (!click.command)
        return result;
    result.kind = PressKind::Command;
    result.id = click.id;
    result.close = true;
    return result;
}

BarRow build_bar_row(const BarFacts &facts, const std::vector<std::string> &plugin_order)
{
    const ThemeSnapshot theme = facts.theme.available ? facts.theme : default_theme(0);
    BarRow row;
    row.background = theme.background.empty() ? std::string(kThemeBackground) : theme.background;
    row.foreground = theme.foreground.empty() ? std::string(kThemeForeground) : theme.foreground;
    row.accent = theme.accent.empty() ? std::string(kThemeAccent) : theme.accent;
    row.urgent = theme.urgent.empty() ? std::string(kThemeUrgent) : theme.urgent;
    row.separator = kSeparator;
    row.separator_color = row.accent;
    row.font_family = theme.font_family.empty() ? std::string(kThemeFont) : theme.font_family;
    row.icon_font_family =
        theme.icon_font_family.empty() ? std::string(kThemeIconFont) : theme.icon_font_family;
    row.font_px = theme.font_size > 0 ? theme.font_size : kThemeFontPx;
    row.height = kBarHeightPx;

    row.left.push_back(plain("system-menu", kIconMenu, "", row.accent, row.accent));

    if (facts.i3.available) {
        const std::vector<I3Workspace> ordered = workspaces_by_index(facts.i3.workspaces);
        bool second = false;
        bool any_focused = false;
        std::string focused_output;
        for (const I3Workspace &workspace : ordered) {
            if (workspace.index > 10)
                second = true;
            if (workspace.focused) {
                any_focused = true;
                focused_output = workspace.output;
            }
        }
        const int span = facts.desk_base > 0 && !facts.screen.empty()
            ? (facts.desk_count >= 1 && facts.desk_count <= 10 ? facts.desk_count : 10)
            : 0;
        auto add_chip = [&](int index, const I3Workspace *workspace) {
            ModuleView module;
            module.id = "workspace";
            const int local = facts.desk_mode == "list" || index <= 10
                ? index
                : ((index - 1) % 10) + 1;
            module.text = std::to_string(local);
            module.workspace_index = index;
            const bool focused = workspace != nullptr && workspace->focused;
            const bool visible = workspace != nullptr && workspace->visible;
            const bool urgent = workspace != nullptr && workspace->urgent;
            const std::string output = workspace == nullptr ? std::string() : workspace->output;
            module.workspace_name = workspace == nullptr || workspace->name.empty()
                ? std::to_string(index)
                : workspace->name;
            const bool other_screen = visible && (!any_focused || output != focused_output);
            if (focused || other_screen) {
                module.background = row.accent;
                module.text_color = row.background;
            } else if (urgent) {
                module.background = row.urgent;
                module.text_color = row.background;
            } else {
                module.text_color = row.foreground;
            }
            row.left.push_back(module);
        };
        if (span > 0) {
            for (int step = 0; step < span; ++step) {
                const int index = facts.desk_base + step;
                const I3Workspace *workspace = nullptr;
                for (const I3Workspace &candidate : ordered) {
                    if (candidate.index == index && candidate.output == facts.screen) {
                        workspace = &candidate;
                        break;
                    }
                }
                add_chip(index, workspace);
            }
        } else {
            for (const I3Workspace &workspace : ordered) {
                if (!facts.screen.empty()) {
                    if (workspace.output != facts.screen)
                        continue;
                } else if (second && !focused_output.empty() && workspace.output != focused_output) {
                    continue;
                }
                add_chip(workspace.index, &workspace);
            }
        }
        if (!facts.i3.mode.empty() && facts.i3.mode != "default") {
            ModuleView mode;
            mode.id = "mode";
            mode.text = facts.i3.mode;
            mode.background = row.urgent;
            mode.text_color = row.background;
            row.left.push_back(mode);
        }
    }

    bool absent = false;
    for (const std::string &id : resolve_plugin_order(plugin_order)) {
        if (hardware_chip(id) && !hardware_present(id, facts)) {
            absent = true;
            continue;
        }
        row.right.push_back(plugin_module(id, facts, row));
    }
    if (absent)
        row.right.push_back(plain("more", nullptr, "\u22EE", row.accent, row.foreground));
    return row;
}
