#include "bar/layout.h"

#include "data/actions.h"
#include "data/json.h"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

#include <sys/stat.h>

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

std::string cached_file_text(const std::string &path, FileTextCache *cache, std::size_t max_bytes)
{
    struct stat st {};
    const bool present = !path.empty() && stat(path.c_str(), &st) == 0;
    if (cache != nullptr && cache->have && cache->path == path && cache->present == present
        && (!present
            || (cache->device == static_cast<unsigned long long>(st.st_dev)
                && cache->inode == static_cast<unsigned long long>(st.st_ino)
                && cache->size == static_cast<long long>(st.st_size)
                && cache->mtime_sec == static_cast<long long>(st.st_mtim.tv_sec)
                && cache->mtime_nsec == st.st_mtim.tv_nsec)))
        return cache->text;

    std::string text;
    if (present) {
        std::ifstream input(path);
        if (input)
            text.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
        if (max_bytes != 0 && text.size() > max_bytes)
            text.resize(max_bytes);
    }
    if (cache != nullptr) {
        cache->have = true;
        cache->path = path;
        cache->present = present;
        cache->device = present ? static_cast<unsigned long long>(st.st_dev) : 0;
        cache->inode = present ? static_cast<unsigned long long>(st.st_ino) : 0;
        cache->size = present ? static_cast<long long>(st.st_size) : 0;
        cache->mtime_sec = present ? static_cast<long long>(st.st_mtim.tv_sec) : 0;
        cache->mtime_nsec = present ? st.st_mtim.tv_nsec : 0;
        cache->reads += 1;
        cache->text = text;
    }
    return text;
}

std::vector<std::string> load_plugin_order()
{
    std::string user;
    const char *config = std::getenv("XDG_CONFIG_HOME");
    if (config != nullptr && config[0] != '\0')
        user = std::string(config) + "/upquick/bar-order";
    else if (const char *home = std::getenv("HOME"); home != nullptr && home[0] != '\0')
        user = std::string(home) + "/.config/upquick/bar-order";
    const std::string system = "/usr/local/share/upquick/bar-order";
    static FileTextCache user_cache;
    static FileTextCache system_cache;
    static std::string user_path;
    static std::string system_path;
    static std::string user_text;
    static std::string system_text;
    static std::vector<std::string> order;
    static bool have = false;
    const std::string next_user = cached_file_text(user, &user_cache, 4096);
    const std::string next_system = cached_file_text(system, &system_cache, 4096);
    if (!have || user != user_path || system != system_path || next_user != user_text || next_system != system_text) {
        const std::vector<std::string> user_ids = parse_plugin_order(next_user);
        if (!user_ids.empty())
            order = resolve_plugin_order(user_ids);
        else {
            const std::vector<std::string> system_ids = parse_plugin_order(next_system);
            order = system_ids.empty() ? builtin_plugin_order() : resolve_plugin_order(system_ids);
        }
        user_path = user;
        system_path = system;
        user_text = next_user;
        system_text = next_system;
        have = true;
    }
    return order;
}

std::string weather_label(bool available, const std::string &text)
{
    if (!available || text.empty())
        return kLabelUnavailable;
    return text;
}

namespace {

int hex_digit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

bool parse_hex_color(const std::string &color, int *red, int *green, int *blue)
{
    if (red == nullptr || green == nullptr || blue == nullptr || color.size() != 7 || color[0] != '#')
        return false;
    int bytes[3] = {};
    for (int i = 0; i < 3; ++i) {
        const int hi = hex_digit(color[static_cast<std::size_t>(1 + i * 2)]);
        const int lo = hex_digit(color[static_cast<std::size_t>(2 + i * 2)]);
        if (hi < 0 || lo < 0)
            return false;
        bytes[i] = hi * 16 + lo;
    }
    *red = bytes[0];
    *green = bytes[1];
    *blue = bytes[2];
    return true;
}

int mix_channel(int from, int toward, int percent)
{
    return (from * (100 - percent) + toward * percent + 50) / 100;
}

// A saved split is one count per output, each at least 1, summing to the pool.
// Anything else uses the even split of that pool.
std::vector<int> single_split(const JsonValue &root, int outputs)
{
    std::vector<int> counts;
    if (outputs <= 0)
        return counts;
    const JsonValue *split = root.find("split");
    if (split != nullptr && split->type == JsonValue::Type::Array
        && static_cast<int>(split->array.size()) == outputs) {
        int sum = 0;
        bool ok = true;
        for (const JsonValue &item : split->array) {
            if (item.type != JsonValue::Type::Number) {
                ok = false;
                break;
            }
            const int value = item.as_int(0);
            if (value < 1) {
                ok = false;
                break;
            }
            sum += value;
            counts.push_back(value);
        }
        if (ok && sum == desk_pool(outputs))
            return counts;
        counts.clear();
    }
    return equal_split(outputs);
}

} // namespace

int desk_group_number(const std::string &mode, const std::vector<int> &split, int index)
{
    if (index < 1)
        return 0;
    if (canonical_desk_mode(mode) == "single")
        return index;
    int start = 1;
    for (int count : split) {
        if (count < 1)
            continue;
        if (index >= start && index < start + count)
            return index - start + 1;
        start += count;
    }
    return 0;
}

std::vector<int> equal_split(int outputs)
{
    std::vector<int> counts;
    if (outputs < 1)
        return counts;
    const int pool = desk_pool(outputs);
    if (outputs > pool) {
        for (int i = 0; i < outputs; ++i)
            counts.push_back(i < pool ? 1 : 0);
        return counts;
    }
    const int base = pool / outputs;
    const int extra = pool % outputs;
    for (int i = 0; i < outputs; ++i)
        counts.push_back(i < extra ? base + 1 : base);
    return counts;
}

std::vector<int> shift_divider(const std::vector<int> &counts, int index, int left)
{
    if (index < 0 || index + 1 >= static_cast<int>(counts.size()))
        return counts;
    const int pair = counts[static_cast<std::size_t>(index)] + counts[static_cast<std::size_t>(index + 1)];
    if (pair < 2)
        return counts;
    int next = left;
    if (next < 1)
        next = 1;
    if (next > pair - 1)
        next = pair - 1;
    std::vector<int> shifted = counts;
    shifted[static_cast<std::size_t>(index)] = next;
    shifted[static_cast<std::size_t>(index + 1)] = pair - next;
    return shifted;
}

bool gesture_enters_edit(int presses, int elapsed_ms, bool moved, bool same_chip)
{
    if (moved || !same_chip || elapsed_ms < 0)
        return false;
    if (presses == 2 && elapsed_ms <= 400)
        return true;
    if (presses == 1 && elapsed_ms >= 500)
        return true;
    return false;
}

int next_desk_workspace(const std::vector<ModuleView> &modules, int selected_index)
{
    int first = -1;
    int selected = -1;
    const int count = static_cast<int>(modules.size());
    for (int i = 0; i < count; ++i) {
        if (modules[static_cast<std::size_t>(i)].id != "workspace")
            continue;
        if (first < 0)
            first = i;
        if (selected < 0 && modules[static_cast<std::size_t>(i)].workspace_index == selected_index)
            selected = i;
    }
    if (first < 0)
        return 0;
    if (selected < 0)
        return modules[static_cast<std::size_t>(first)].workspace_index;
    for (int i = selected + 1; i < count; ++i) {
        if (modules[static_cast<std::size_t>(i)].id == "workspace")
            return modules[static_cast<std::size_t>(i)].workspace_index;
    }
    return modules[static_cast<std::size_t>(first)].workspace_index;
}

namespace {

bool desk_focus_stop(const ModuleView &module)
{
    return module.id == "workspace" || module.id == "desk-divider";
}

DeskFocus desk_focus_of(const ModuleView &module)
{
    DeskFocus focus;
    focus.kind = module.id == "desk-divider" ? DeskFocusKind::Divider : DeskFocusKind::Chip;
    focus.index = module.workspace_index;
    return focus;
}

} // namespace

DeskFocus next_desk_focus(const std::vector<ModuleView> &modules, DeskFocus current)
{
    int first = -1;
    int selected = -1;
    const int count = static_cast<int>(modules.size());
    for (int i = 0; i < count; ++i) {
        const ModuleView &module = modules[static_cast<std::size_t>(i)];
        if (!desk_focus_stop(module))
            continue;
        if (first < 0)
            first = i;
        if (selected < 0 && current.kind != DeskFocusKind::None) {
            const DeskFocus here = desk_focus_of(module);
            if (here.kind == current.kind && here.index == current.index)
                selected = i;
        }
    }
    if (first < 0)
        return {};
    if (selected < 0)
        return desk_focus_of(modules[static_cast<std::size_t>(first)]);
    for (int i = selected + 1; i < count; ++i) {
        if (desk_focus_stop(modules[static_cast<std::size_t>(i)]))
            return desk_focus_of(modules[static_cast<std::size_t>(i)]);
    }
    return desk_focus_of(modules[static_cast<std::size_t>(first)]);
}

std::vector<int> desk_split_from_row(const std::vector<ModuleView> &modules)
{
    std::vector<int> counts;
    int group = 0;
    bool saw = false;
    for (const ModuleView &module : modules) {
        if (module.id == "workspace") {
            ++group;
            saw = true;
            continue;
        }
        if (module.id != "desk-divider")
            continue;
        counts.push_back(group);
        group = 0;
        saw = true;
    }
    if (saw)
        counts.push_back(group);
    return counts;
}

int desk_divider_nudge(const std::vector<int> &counts, int divider_index, int direction)
{
    if (divider_index < 0 || divider_index + 1 >= static_cast<int>(counts.size()))
        return 0;
    const int left = counts[static_cast<std::size_t>(divider_index)];
    const std::vector<int> shifted = shift_divider(counts, divider_index, left + direction);
    return shifted[static_cast<std::size_t>(divider_index)];
}

WorkspacePress workspace_press_result(bool editing, bool gesture)
{
    if (editing)
        return WorkspacePress::Naming;
    if (gesture)
        return WorkspacePress::Edit;
    return WorkspacePress::Show;
}

std::string chip_label(int station, const std::string &name)
{
    const std::string number = std::to_string(station);
    if (name.empty())
        return number;
    return number + " " + name;
}

void desk_name_select(DeskNameDraft *draft, int station, const std::string &saved_name)
{
    if (draft == nullptr)
        return;
    draft->station = station >= 1 && station <= 20 ? station : 0;
    draft->text = draft->station == 0 ? std::string() : saved_name;
}

std::string desk_name_enter(DeskNameDraft *draft)
{
    if (draft == nullptr)
        return {};
    std::size_t begin = 0;
    std::size_t end = draft->text.size();
    while (begin < end && (draft->text[begin] == ' ' || draft->text[begin] == '\t'))
        ++begin;
    while (end > begin && (draft->text[end - 1] == ' ' || draft->text[end - 1] == '\t'))
        --end;
    draft->text = draft->text.substr(begin, end - begin);
    return draft->text;
}

DeskEnterAction desk_enter_action(bool auto_repeat)
{
    if (auto_repeat)
        return {};
    DeskEnterAction action;
    action.save = true;
    action.leave = true;
    return action;
}

DeskTabAction desk_tab_action(bool auto_repeat)
{
    if (auto_repeat)
        return {};
    DeskTabAction action;
    action.save = true;
    action.advance = true;
    return action;
}

std::string mix_hex(const std::string &color, const std::string &toward, int toward_percent)
{
    int red = 0;
    int green = 0;
    int blue = 0;
    int to_red = 0;
    int to_green = 0;
    int to_blue = 0;
    if (!parse_hex_color(color, &red, &green, &blue) || !parse_hex_color(toward, &to_red, &to_green, &to_blue))
        return color;
    if (toward_percent < 0)
        toward_percent = 0;
    if (toward_percent > 100)
        toward_percent = 100;
    const int mixed_red = mix_channel(red, to_red, toward_percent);
    const int mixed_green = mix_channel(green, to_green, toward_percent);
    const int mixed_blue = mix_channel(blue, to_blue, toward_percent);
    const char *digits = "0123456789abcdef";
    std::string out = "#";
    const int channels[] = {mixed_red, mixed_green, mixed_blue};
    for (int channel : channels) {
        out.push_back(digits[(channel >> 4) & 0xf]);
        out.push_back(digits[channel & 0xf]);
    }
    return out;
}

void desk_names_from_screens(const std::string &screens, std::string names[100])
{
    if (names == nullptr)
        return;
    for (int i = 0; i < 100; ++i)
        names[i].clear();
    JsonValue root;
    if (!json_parse(screens, &root) || root.type != JsonValue::Type::Object)
        return;
    const JsonValue *map = root.find("names");
    if (map == nullptr || map->type != JsonValue::Type::Object)
        return;
    for (int index = 1; index <= 99; ++index) {
        if (!desk_name_index_ok(index))
            continue;
        const JsonValue *value = map->find(std::to_string(index));
        if (value != nullptr && value->type == JsonValue::Type::String)
            names[index] = value->text;
    }
}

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
        bool placed = false;
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
    };
    std::vector<Output> primary;
    std::vector<Output> rest;
    for (const JsonValue &item : list->array) {
        if (item.type != JsonValue::Type::Object)
            continue;
        const JsonValue *name = item.find("name");
        if (name == nullptr || name->type != JsonValue::Type::String || name->text.empty())
            continue;
        bool enabled = true;
        if (const JsonValue *field = item.find("enabled"))
            enabled = field->as_bool(true);
        if (!enabled)
            continue;
        Output output;
        output.name = name->text;
        if (const JsonValue *flag = item.find("primary"))
            output.primary = flag->as_bool(false);
        const JsonValue *width = item.find("width");
        const JsonValue *height = item.find("height");
        const JsonValue *x = item.find("x");
        const JsonValue *y = item.find("y");
        if (width != nullptr && height != nullptr && x != nullptr && y != nullptr
            && width->type == JsonValue::Type::Number && height->type == JsonValue::Type::Number
            && x->type == JsonValue::Type::Number && y->type == JsonValue::Type::Number
            && width->as_int(0) > 0 && height->as_int(0) > 0) {
            output.placed = true;
            output.x = x->as_int(0);
            output.y = y->as_int(0);
            output.width = width->as_int(0);
            output.height = height->as_int(0);
        }
        if (output.primary)
            primary.push_back(std::move(output));
        else
            rest.push_back(std::move(output));
    }
    primary.insert(primary.end(), rest.begin(), rest.end());
    std::vector<Output> kept;
    std::string kept_name = screen;
    for (Output &output : primary) {
        if (output.placed) {
            bool clone = false;
            std::string owner;
            for (const Output &prior : kept) {
                if (prior.placed && prior.x == output.x && prior.y == output.y && prior.width == output.width
                    && prior.height == output.height) {
                    clone = true;
                    owner = prior.name;
                    break;
                }
            }
            if (clone) {
                if (output.name == screen)
                    kept_name = owner;
                continue;
            }
        }
        kept.push_back(std::move(output));
    }
    primary.swap(kept);
    const int outputs = static_cast<int>(primary.size());
    const std::vector<int> split = single_split(root, outputs);
    int start = 1;
    for (int index = 0; index < outputs; ++index) {
        const Output &output = primary[static_cast<std::size_t>(index)];
        const int count = index < static_cast<int>(split.size()) ? split[static_cast<std::size_t>(index)] : 0;
        if (output.name == kept_name) {
            place.count = count;
            place.base = start;
            return place;
        }
        start += count;
    }
    return place;
}

std::vector<DeskPaintRect> desk_chip_marks(DeskChipFrame frame, int x, int width, int height, int text_width,
                                           bool caret_on)
{
    std::vector<DeskPaintRect> marks;
    if (frame == DeskChipFrame::None || width < 6 || height < 6)
        return marks;
    if (frame == DeskChipFrame::Editing) {
        DeskPaintRect line;
        line.x = x;
        line.y = height - 2;
        line.width = width;
        line.height = 2;
        marks.push_back(line);
        return marks;
    }
    DeskPaintRect top;
    top.x = x + 1;
    top.y = 1;
    top.width = width - 2;
    top.height = 2;
    DeskPaintRect bottom = top;
    bottom.y = height - 3;
    DeskPaintRect left;
    left.x = x + 1;
    left.y = 1;
    left.width = 2;
    left.height = height - 2;
    DeskPaintRect right = left;
    right.x = x + width - 3;
    marks.push_back(top);
    marks.push_back(bottom);
    marks.push_back(left);
    marks.push_back(right);
    if (!caret_on)
        return marks;
    int caret_x = x + (width - text_width) / 2 + text_width + 2;
    const int min_x = x + 4;
    const int max_x = x + width - 4;
    if (caret_x < min_x)
        caret_x = min_x;
    if (caret_x > max_x)
        caret_x = max_x;
    DeskPaintRect caret;
    caret.x = caret_x;
    caret.y = 6;
    caret.width = 2;
    caret.height = height - 12;
    marks.push_back(caret);
    return marks;
}

std::string desk_edit_owner(const std::string &file)
{
    const std::size_t nl = file.find('\n');
    if (nl == std::string::npos)
        return {};
    std::string owner = file.substr(nl + 1);
    while (!owner.empty() && (owner.back() == '\n' || owner.back() == '\r' || owner.back() == ' '))
        owner.pop_back();
    std::size_t start = 0;
    while (start < owner.size() && (owner[start] == ' ' || owner[start] == '\t'))
        ++start;
    owner = owner.substr(start);
    if (owner.find('\n') != std::string::npos)
        return {};
    return owner;
}

bool desk_editing_from_screens(const std::string &screens)
{
    JsonValue root;
    if (!json_parse(screens, &root) || root.type != JsonValue::Type::Object)
        return false;
    const JsonValue *editing = root.find("editing");
    if (editing == nullptr)
        return false;
    return editing->as_bool(false);
}

std::vector<int> desk_split_from_screens(const std::string &screens)
{
    JsonValue root;
    if (!json_parse(screens, &root) || root.type != JsonValue::Type::Object)
        return {};
    const JsonValue *split = root.find("split");
    if (split == nullptr || split->type != JsonValue::Type::Array)
        return {};
    std::vector<int> counts;
    for (const JsonValue &item : split->array) {
        if (item.type != JsonValue::Type::Number)
            return {};
        counts.push_back(item.as_int(0));
    }
    return counts;
}

std::string desk_mode_from_screens(const std::string &screens)
{
    JsonValue root;
    if (!json_parse(screens, &root) || root.type != JsonValue::Type::Object)
        return canonical_desk_mode("");
    const JsonValue *mode = root.find("mode");
    if (mode == nullptr || mode->type != JsonValue::Type::String)
        return canonical_desk_mode("");
    return canonical_desk_mode(mode->text);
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

int desk_showing_index(const std::string &pin, const std::vector<I3Workspace> &workspaces)
{
    int visible = 0;
    for (const I3Workspace &workspace : workspaces) {
        if (!pin.empty() && workspace.output != pin)
            continue;
        if (workspace.focused && workspace.index > 0)
            return workspace.index;
        if (workspace.visible && visible == 0 && workspace.index > 0)
            visible = workspace.index;
    }
    return visible;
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

bool displays_name_card(bool sheet_open, bool output_on)
{
    return sheet_open && output_on;
}

bool displays_sheet_open(const std::string &body, bool owner_alive)
{
    if (!owner_alive || body.size() < 6 || body.compare(0, 4, "pid=") != 0)
        return false;
    int pid = 0;
    for (std::size_t i = 4; i < body.size(); ++i) {
        const char c = body[i];
        if (c == '\n' || c == '\r')
            break;
        if (c < '0' || c > '9')
            return false;
        pid = pid * 10 + (c - '0');
        if (pid > 4194304)
            return false;
    }
    return pid > 1;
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
    row.desk_editing = facts.desk_editing;
    row.desk_mode = canonical_desk_mode(facts.desk_mode);
    row.desk_base = facts.desk_base;
    row.desk_split = facts.desk_split;
    for (int index = 0; index < 100; ++index)
        row.desk_names[index] = facts.desk_names[index];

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
        const bool pinned = facts.desk_base > 0 && !facts.screen.empty();
        int span = facts.desk_count;
        if (span < 0 || span > 20)
            span = 0;
        const std::string painted = canonical_desk_mode(facts.desk_mode);
        auto add_chip = [&](int index, const I3Workspace *workspace) {
            ModuleView module;
            module.id = "workspace";
            const int shown = facts.desk_editing
                ? desk_group_number(painted, facts.desk_split.empty() ? equal_split(1) : facts.desk_split, index)
                : desk_shown_number(painted, facts.desk_base, index);
            std::string name;
            if (desk_name_index_ok(index))
                name = facts.desk_names[index];
            module.text = chip_label(shown, name);
            module.workspace_index = index;
            const bool focused = workspace != nullptr && workspace->focused;
            const bool visible = workspace != nullptr && workspace->visible;
            const bool urgent = workspace != nullptr && workspace->urgent;
            const bool occupied = workspace != nullptr && workspace->occupied;
            const std::string output = workspace == nullptr ? std::string() : workspace->output;
            module.workspace_name = workspace == nullptr || workspace->name.empty()
                ? std::to_string(index)
                : workspace->name;
            const bool other_screen = visible && (!any_focused || output != focused_output);
            const bool showing = focused || other_screen;
            if (showing && occupied && urgent) {
                module.background = row.urgent;
                module.text_color = row.background;
            } else if (showing && occupied) {
                module.background = row.accent;
                module.text_color = row.background;
            } else if (showing && !urgent) {
                module.background = mix_hex(row.accent, row.background, 30);
                module.text_color = row.background;
            } else if (urgent) {
                module.background = row.urgent;
                module.text_color = row.background;
            } else if (occupied) {
                module.text_color = row.foreground;
            } else {
                module.text_color = mix_hex(row.foreground, row.background, 55);
            }
            row.left.push_back(module);
        };
        const bool pool_edit = facts.desk_editing;
        auto add_edit_number = [&](int number) {
            const I3Workspace *on_screen = nullptr;
            const I3Workspace *elsewhere = nullptr;
            for (const I3Workspace &candidate : ordered) {
                if (candidate.index != number)
                    continue;
                if (facts.screen.empty() || candidate.output == facts.screen)
                    on_screen = &candidate;
                else if (elsewhere == nullptr)
                    elsewhere = &candidate;
            }
            if (on_screen != nullptr) {
                add_chip(number, on_screen);
                return;
            }
            if (elsewhere != nullptr) {
                I3Workspace quiet = *elsewhere;
                quiet.visible = false;
                quiet.focused = false;
                add_chip(number, &quiet);
                return;
            }
            add_chip(number, nullptr);
        };
        if (pool_edit) {
            const std::vector<int> groups = facts.desk_split.empty() ? equal_split(1) : facts.desk_split;
            int number = 1;
            int divider_index = 0;
            for (std::size_t group = 0; group < groups.size(); ++group) {
                if (group > 0) {
                    ModuleView divider;
                    divider.id = "desk-divider";
                    divider.text = "|";
                    divider.text_color = row.accent;
                    divider.workspace_index = divider_index;
                    row.left.push_back(divider);
                    ++divider_index;
                }
                int count = groups[group];
                if (count < 0)
                    count = 0;
                for (int step = 0; step < count; ++step, ++number)
                    add_edit_number(number);
            }
        } else if (pinned) {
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

    if (!facts.desk_editing) {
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
    }
    return row;
}
