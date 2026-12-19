#include "menu/catalog.h"

#include "data/actions.h"
#include "data/json.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

namespace {

std::string trim(const std::string &text)
{
    std::size_t start = 0;
    while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start])) != 0)
        ++start;
    std::size_t end = text.size();
    while (end > start && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0)
        --end;
    return text.substr(start, end - start);
}

bool truthy(const std::string &value)
{
    return value == "true" || value == "True" || value == "1";
}

bool listed_token(const std::string &list, const std::string &token)
{
    std::string item;
    for (std::size_t i = 0; i <= list.size(); ++i) {
        if (i == list.size() || list[i] == ';') {
            if (trim(item) == token && !token.empty())
                return true;
            item.clear();
        } else {
            item.push_back(list[i]);
        }
    }
    return false;
}

bool try_exec_ok(const std::string &raw)
{
    std::string token = trim(raw);
    const auto space = token.find_first_of(" \t");
    if (space != std::string::npos)
        token.resize(space);
    if (token.empty())
        return false;
    if (token.find('/') != std::string::npos)
        return access(token.c_str(), X_OK) == 0;
    const char *path = std::getenv("PATH");
    if (path == nullptr || path[0] == '\0')
        path = "/usr/local/bin:/usr/bin:/bin";
    std::string dir;
    const std::string path_text(path);
    for (std::size_t i = 0; i <= path_text.size(); ++i) {
        if (i == path_text.size() || path_text[i] == ':') {
            if (!dir.empty()) {
                const std::string full = dir + "/" + token;
                if (access(full.c_str(), X_OK) == 0)
                    return true;
            }
            dir.clear();
        } else {
            dir.push_back(path_text[i]);
        }
    }
    return false;
}

std::string read_limited(const std::string &path, std::size_t cap)
{
    std::ifstream input(path);
    if (!input)
        return {};
    std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (text.size() > cap)
        text.resize(cap);
    return text;
}

bool name_rank(const DesktopApp &left, const DesktopApp &right)
{
    if (left.name != right.name)
        return left.name < right.name;
    return left.id < right.id;
}

bool id_ok(const std::string &id)
{
    if (id.empty() || id.size() > 128 || id[0] == '-' || id.find("..") != std::string::npos)
        return false;
    for (unsigned char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.'
            || c == '_' || c == '+' || c == '-';
        if (!ok)
            return false;
    }
    return true;
}

void scan_apps(const std::string &directory, const std::string &show_in, bool overwrite,
               std::vector<DesktopApp> *apps)
{
    if (apps == nullptr || directory.empty())
        return;
    DIR *listing = opendir(directory.c_str());
    if (listing == nullptr)
        return;
    while (const dirent *entry = readdir(listing)) {
        const char *name = entry->d_name;
        if (name == nullptr || name[0] == '.')
            continue;
        const std::string file(name);
        const std::string suffix = ".desktop";
        if (file.size() <= suffix.size() || file.compare(file.size() - suffix.size(), suffix.size(), suffix) != 0)
            continue;
        const std::string id = file.substr(0, file.size() - suffix.size());
        if (!id_ok(id))
            continue;
        bool seen = false;
        for (const DesktopApp &app : *apps) {
            if (app.id == id) {
                seen = true;
                break;
            }
        }
        if (seen && !overwrite)
            continue;
        const std::string text = read_limited(directory + "/" + file, 256 * 1024);
        std::string title;
        if (!desktop_entry_name(text, show_in, &title) || title.empty())
            continue;
        if (seen) {
            for (DesktopApp &app : *apps) {
                if (app.id == id)
                    app.name = title;
            }
        } else {
            apps->push_back(DesktopApp{id, title});
        }
    }
    closedir(listing);
}

const char *kPages[] = {
    "main", "apps", "learn", "capture", "style", "wallpaper", "setup", "install", "session", "system",
    "themes", "fonts", "keys", "pick",
};

const char *kTools[] = {"power", "lock", "monitors", "notifications", "ai-usage", "bar-order", "bluetooth"};

bool listed_name(const char *const *names, std::size_t count, const std::string &page)
{
    for (std::size_t i = 0; i < count; ++i) {
        if (page == names[i])
            return true;
    }
    return false;
}

const char *kFonts[] = {
    "JetBrains Mono",
    "JetBrainsMono Nerd Font",
    "JetBrainsMono Nerd Font Mono",
    "Fira Code",
    "FiraCode Nerd Font",
    "FiraCode Nerd Font Mono",
    "DejaVu Sans Mono",
    "Ubuntu Mono",
    "Liberation Mono",
    "Noto Sans Mono",
    "Source Code Pro",
    "SauceCodePro Nerd Font",
    "Hack",
    "Hack Nerd Font",
    "Cascadia Code",
    "CaskaydiaCove Nerd Font",
    "Iosevka",
    "Iosevka Nerd Font",
    "MesloLGS NF",
    "MesloLGM Nerd Font",
    "Roboto Mono",
    "Inconsolata",
    "Inconsolata Nerd Font",
    "IBM Plex Mono",
    "Go Mono",
    "Anonymous Pro",
    "Cousine",
    "Nimbus Mono PS",
    "Adwaita Mono",
    "FreeMono",
    "Monospace",
};

} // namespace

bool desktop_entry_name(const std::string &text, const std::string &show_in, std::string *name)
{
    if (name != nullptr)
        name->clear();
    bool in_entry = false;
    bool hidden = false;
    bool nodisplay = false;
    bool type_set = false;
    bool type_ok = false;
    bool only_set = false;
    bool only_match = false;
    bool not_show = false;
    bool try_set = false;
    bool try_ok = false;
    std::string title;
    std::string line;
    for (std::size_t i = 0; i <= text.size(); ++i) {
        if (i != text.size() && text[i] != '\n') {
            if (text[i] != '\r')
                line.push_back(text[i]);
            continue;
        }
        const std::string row = trim(line);
        line.clear();
        if (row.empty() || row[0] == '#')
            continue;
        if (row[0] == '[') {
            in_entry = row == "[Desktop Entry]";
            continue;
        }
        if (!in_entry)
            continue;
        const auto eq = row.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string key = trim(row.substr(0, eq));
        const std::string value = trim(row.substr(eq + 1));
        if (key == "Hidden")
            hidden = truthy(value);
        else if (key == "NoDisplay")
            nodisplay = truthy(value);
        else if (key == "Type") {
            type_set = true;
            type_ok = value == "Application";
        } else if (key == "OnlyShowIn") {
            only_set = !value.empty();
            only_match = listed_token(value, show_in);
        } else if (key == "NotShowIn") {
            not_show = listed_token(value, show_in);
        } else if (key == "TryExec") {
            try_set = true;
            try_ok = try_exec_ok(value);
        } else if (key == "Name") {
            title = value;
        }
    }
    if (hidden || nodisplay || title.empty())
        return false;
    if (type_set && !type_ok)
        return false;
    if (only_set && !only_match)
        return false;
    if (not_show)
        return false;
    if (try_set && !try_ok)
        return false;
    if (name != nullptr)
        *name = title;
    return true;
}

std::vector<DesktopApp> desktop_apps(const std::string &home, const std::string &data_dirs,
                                     const std::string &show_in)
{
    std::vector<DesktopApp> apps;
    if (!home.empty())
        scan_apps(home + "/.local/share/applications", show_in, true, &apps);
    std::string dirs = data_dirs;
    if (dirs.empty())
        dirs = "/usr/local/share:/usr/share";
    std::string dir;
    for (std::size_t i = 0; i <= dirs.size(); ++i) {
        if (i == dirs.size() || dirs[i] == ':') {
            if (!dir.empty())
                scan_apps(dir + "/applications", show_in, false, &apps);
            dir.clear();
        } else {
            dir.push_back(dirs[i]);
        }
    }
    std::sort(apps.begin(), apps.end(), name_rank);
    return apps;
}

std::string apps_json(const std::vector<DesktopApp> &apps)
{
    JsonWriter writer;
    writer.begin_object();
    writer.key("apps");
    writer.begin_array();
    for (const DesktopApp &app : apps) {
        writer.begin_object();
        writer.key("id");
        writer.string(app.id);
        writer.key("name");
        writer.string(app.name);
        writer.end_object();
    }
    writer.end_array();
    writer.end_object();
    return writer.str();
}

std::vector<std::string> theme_names(const std::string &directory)
{
    std::vector<std::string> names;
    if (directory.empty())
        return names;
    DIR *listing = opendir(directory.c_str());
    if (listing == nullptr)
        return names;
    while (const dirent *entry = readdir(listing)) {
        const char *raw = entry->d_name;
        if (raw == nullptr || raw[0] == '.')
            continue;
        std::string name(raw);
        const std::string suffix = ".toml";
        if (name.size() > suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0)
            name.resize(name.size() - suffix.size());
        if (name.empty() || name[0] == '-' || name.find("..") != std::string::npos)
            continue;
        bool ok = true;
        for (unsigned char c : name) {
            const bool digit = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.'
                || c == '_' || c == '-';
            if (!digit) {
                ok = false;
                break;
            }
        }
        if (!ok)
            continue;
        bool seen = false;
        for (const std::string &item : names) {
            if (item == name)
                seen = true;
        }
        if (!seen)
            names.push_back(name);
    }
    closedir(listing);
    std::sort(names.begin(), names.end());
    return names;
}

std::string themes_json(const std::vector<std::string> &names)
{
    JsonWriter writer;
    writer.begin_object();
    writer.key("themes");
    writer.begin_array();
    for (const std::string &name : names)
        writer.string(name);
    writer.end_array();
    writer.end_object();
    return writer.str();
}

std::vector<std::string> font_choices()
{
    return std::vector<std::string>(std::begin(kFonts), std::end(kFonts));
}

bool font_choice(const std::string &name)
{
    for (const char *font : kFonts) {
        if (name == font)
            return true;
    }
    return false;
}

std::string fonts_json()
{
    JsonWriter writer;
    writer.begin_object();
    writer.key("fonts");
    writer.begin_array();
    for (const char *font : kFonts)
        writer.string(font);
    writer.end_array();
    writer.end_object();
    return writer.str();
}

std::vector<KeyRow> key_rows(const std::string &toml)
{
    std::vector<KeyRow> rows;
    std::string line;
    for (std::size_t i = 0; i <= toml.size(); ++i) {
        if (i != toml.size() && toml[i] != '\n') {
            if (toml[i] != '\r')
                line.push_back(toml[i]);
            continue;
        }
        const std::string row = trim(line);
        line.clear();
        if (row.size() < 5 || row[0] != '"')
            continue;
        const auto end = row.find('"', 1);
        if (end == std::string::npos)
            continue;
        const auto desc_at = row.find("desc");
        if (desc_at == std::string::npos)
            continue;
        const auto quote = row.find('"', desc_at);
        if (quote == std::string::npos)
            continue;
        const auto close = row.find('"', quote + 1);
        if (close == std::string::npos)
            continue;
        KeyRow item;
        item.keys = row.substr(1, end - 1);
        item.desc = row.substr(quote + 1, close - quote - 1);
        if (!item.keys.empty() && !item.desc.empty())
            rows.push_back(std::move(item));
    }
    return rows;
}

std::string keys_json(const std::vector<KeyRow> &rows)
{
    JsonWriter writer;
    writer.begin_object();
    writer.key("keys");
    writer.begin_array();
    for (const KeyRow &row : rows) {
        writer.begin_object();
        writer.key("keys");
        writer.string(row.keys);
        writer.key("desc");
        writer.string(row.desc);
        writer.end_object();
    }
    writer.end_array();
    writer.end_object();
    return writer.str();
}

static bool current_mode_line(const std::string &row, int *width, int *height)
{
    if (width == nullptr || height == nullptr || row.find('*') == std::string::npos)
        return false;
    int mode_width = 0;
    int mode_height = 0;
    int used = 0;
    if (std::sscanf(row.c_str(), "%dx%d%n", &mode_width, &mode_height, &used) != 2 || mode_width <= 0
        || mode_height <= 0)
        return false;
    if (static_cast<std::size_t>(used) < row.size()) {
        const char next = row[static_cast<std::size_t>(used)];
        if (next != ' ' && next != 'i' && next != '\t')
            return false;
    }
    *width = mode_width;
    *height = mode_height;
    return true;
}

static void apply_interface_scale(ScreenOutput *output, int panel_width, int panel_height)
{
    if (output == nullptr || panel_width <= 0 || panel_height <= 0 || output->width <= 0 || output->height <= 0)
        return;
    const double width_ratio = static_cast<double>(panel_width) / static_cast<double>(output->width);
    const double height_ratio = static_cast<double>(panel_height) / static_cast<double>(output->height);
    struct Factor {
        double value;
        const char *label;
    };
    const Factor factors[] = {{1, "1"}, {1.25, "1.25"}, {1.6, "1.6"}, {2, "2"}, {3, "3"}, {4, "4"}};
    for (const Factor &factor : factors) {
        if (std::fabs(width_ratio - factor.value) < 0.08 && std::fabs(height_ratio - factor.value) < 0.08) {
            output->scale = factor.label;
            return;
        }
    }
}

std::vector<ScreenOutput> parse_screens(const std::string &xrandr)
{
    std::vector<ScreenOutput> outputs;
    int current = -1;
    int panel_width = 0;
    int panel_height = 0;
    auto finish = [&]() {
        if (current >= 0)
            apply_interface_scale(&outputs[static_cast<std::size_t>(current)], panel_width, panel_height);
        current = -1;
        panel_width = 0;
        panel_height = 0;
    };
    std::string line;
    for (std::size_t i = 0; i <= xrandr.size(); ++i) {
        if (i != xrandr.size() && xrandr[i] != '\n') {
            line.push_back(xrandr[i]);
            continue;
        }
        const std::string row = trim(line);
        line.clear();
        if (row.find(" disconnected") != std::string::npos) {
            finish();
            continue;
        }
        const auto connected = row.find(" connected");
        if (connected != std::string::npos && connected != 0) {
            finish();
            ScreenOutput output;
            output.name = row.substr(0, connected);
            if (!screen_name_ok(output.name))
                continue;
            output.primary = row.find(" connected primary") != std::string::npos;
            const auto mode_at = row.find_first_of("0123456789", connected);
            if (mode_at == std::string::npos) {
                output.enabled = false;
                outputs.push_back(std::move(output));
                current = static_cast<int>(outputs.size()) - 1;
                continue;
            }
            int width = 0;
            int height = 0;
            int x = 0;
            int y = 0;
            char mark_x = 0;
            char mark_plus_a = 0;
            const int matched = std::sscanf(row.c_str() + mode_at, "%dx%d%c%d%c%d", &width, &height, &mark_x, &x,
                                             &mark_plus_a, &y);
            if (matched != 6 || (mark_x != '+' && mark_x != '-') || (mark_plus_a != '+' && mark_plus_a != '-')
                || width <= 0 || height <= 0)
                continue;
            if (mark_x == '-')
                x = -x;
            if (mark_plus_a == '-')
                y = -y;
            output.width = width;
            output.height = height;
            output.x = x;
            output.y = y;
            output.mode = std::to_string(width) + "x" + std::to_string(height);
            outputs.push_back(std::move(output));
            current = static_cast<int>(outputs.size()) - 1;
            continue;
        }
        int mode_width = 0;
        int mode_height = 0;
        if (current >= 0 && panel_width == 0 && current_mode_line(row, &mode_width, &mode_height)) {
            panel_width = mode_width;
            panel_height = mode_height;
        }
    }
    finish();
    return outputs;
}

namespace {

bool hex_digit(unsigned char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

bool mac_hex(const std::string &text, std::size_t at, std::string *hex)
{
    if (hex == nullptr || at + 17 > text.size())
        return false;
    std::string out;
    out.reserve(12);
    for (int i = 0; i < 17; ++i) {
        const unsigned char c = static_cast<unsigned char>(text[at + static_cast<std::size_t>(i)]);
        if (i % 3 == 2) {
            if (c != ':')
                return false;
            continue;
        }
        if (!hex_digit(c))
            return false;
        out.push_back(c >= 'a' && c <= 'f' ? static_cast<char>(c - 32) : static_cast<char>(c));
    }
    *hex = std::move(out);
    return true;
}

bool listed_hex(const std::vector<std::string> &ids, const std::string &id)
{
    for (const std::string &entry : ids) {
        if (entry == id)
            return true;
    }
    return false;
}

struct BluetoothDevice {
    std::string address;
    std::string name;
    bool connected = false;
};

std::string trim_line(const std::string &text)
{
    std::size_t start = 0;
    while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start])) != 0)
        ++start;
    std::size_t end = text.size();
    while (end > start && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0)
        --end;
    return text.substr(start, end - start);
}

void read_lines(const std::string &text, const std::function<void(const std::string &)> &fn)
{
    std::string line;
    for (std::size_t i = 0; i <= text.size(); ++i) {
        if (i != text.size() && text[i] != '\n') {
            if (text[i] != '\r')
                line.push_back(text[i]);
            continue;
        }
        fn(trim_line(line));
        line.clear();
    }
}

} // namespace

std::string bluetooth_json(const std::string &show, const std::string &paired, const std::string &connected)
{
    bool available = false;
    bool powered = false;
    read_lines(show, [&](const std::string &row) {
        if (row.rfind("Controller ", 0) == 0) {
            std::string hex;
            if (mac_hex(row, 11, &hex))
                available = true;
        } else if (row.rfind("Powered: ", 0) == 0) {
            std::string value = row.substr(9);
            const std::size_t space = value.find(' ');
            if (space != std::string::npos)
                value.resize(space);
            if (value == "yes")
                powered = true;
            else if (value == "no")
                powered = false;
        }
    });

    JsonWriter writer;
    writer.begin_object();
    writer.key("available");
    writer.boolean(available);
    writer.key("powered");
    writer.boolean(available && powered);
    writer.key("devices");
    writer.begin_array();
    if (available) {
        std::vector<std::string> live;
        read_lines(connected, [&](const std::string &row) {
            if (row.rfind("Device ", 0) != 0)
                return;
            std::string hex;
            if (!mac_hex(row, 7, &hex) || listed_hex(live, hex))
                return;
            if (row.size() == 24 || (row.size() > 24 && row[24] == ' '))
                live.push_back(hex);
        });
        std::vector<BluetoothDevice> devices;
        read_lines(paired, [&](const std::string &row) {
            if (devices.size() >= 64 || row.rfind("Device ", 0) != 0)
                return;
            std::string hex;
            if (!mac_hex(row, 7, &hex))
                return;
            if (row.size() != 24 && (row.size() < 25 || row[24] != ' '))
                return;
            for (const BluetoothDevice &have : devices) {
                if (have.address == hex)
                    return;
            }
            BluetoothDevice device;
            device.address = hex;
            device.connected = listed_hex(live, hex);
            if (row.size() > 25)
                device.name = row.substr(25);
            if (device.name.size() > 128)
                device.name.resize(128);
            if (device.name.empty())
                device.name = hex;
            devices.push_back(std::move(device));
        });
        for (const BluetoothDevice &device : devices) {
            writer.begin_object();
            writer.key("address");
            writer.string(device.address);
            writer.key("name");
            writer.string(device.name);
            writer.key("connected");
            writer.boolean(device.connected);
            writer.end_object();
        }
    }
    writer.end_array();
    writer.end_object();
    return writer.str();
}

std::string screens_json(const std::vector<ScreenOutput> &outputs)
{
    JsonWriter writer;
    writer.begin_object();
    writer.key("outputs");
    writer.begin_array();
    for (const ScreenOutput &output : outputs) {
        writer.begin_object();
        writer.key("name");
        writer.string(output.name);
        writer.key("primary");
        writer.boolean(output.primary);
        writer.key("enabled");
        writer.boolean(output.enabled);
        writer.key("mode");
        writer.string(output.mode);
        writer.key("width");
        writer.integer(output.width);
        writer.key("height");
        writer.integer(output.height);
        writer.key("x");
        writer.integer(output.x);
        writer.key("y");
        writer.integer(output.y);
        if (!output.scale.empty()) {
            writer.key("scale");
            writer.string(output.scale);
        }
        writer.end_object();
    }
    writer.end_array();
    writer.end_object();
    return writer.str();
}

bool screen_name_ok(const std::string &name)
{
    if (name.empty() || name.size() > 64 || name[0] == '-' || name.find("..") != std::string::npos)
        return false;
    for (unsigned char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.'
            || c == '_' || c == '+' || c == '-';
        if (!ok)
            return false;
    }
    return true;
}

std::vector<std::string> xrandr_apply_argv(const std::vector<ScreenOutput> &outputs)
{
    std::vector<std::string> argv = {"xrandr"};
    for (const ScreenOutput &output : outputs) {
        if (!screen_name_ok(output.name) || output.mode.empty())
            continue;
        argv.push_back("--output");
        argv.push_back(output.name);
        argv.push_back("--mode");
        argv.push_back(output.mode);
        argv.push_back("--pos");
        argv.push_back(std::to_string(output.x) + "x" + std::to_string(output.y));
        argv.push_back("--rotate");
        argv.push_back("normal");
        if (output.primary)
            argv.push_back("--primary");
    }
    if (argv.size() == 1)
        return {};
    return argv;
}

std::string pick_json(const std::string &title, const std::vector<std::string> &rows)
{
    JsonWriter writer;
    writer.begin_object();
    writer.key("title");
    writer.string(title);
    writer.key("rows");
    writer.begin_array();
    for (const std::string &row : rows)
        writer.string(row);
    writer.end_array();
    writer.end_object();
    return writer.str();
}

std::string menu_page_json(const std::string &page)
{
    JsonWriter writer;
    writer.begin_object();
    writer.key("page");
    writer.string(menu_page_name(page) ? page : "main");
    writer.end_object();
    return writer.str();
}

bool menu_page_name(const std::string &page)
{
    return listed_name(kPages, sizeof kPages / sizeof kPages[0], page);
}

bool tool_page_name(const std::string &page)
{
    return listed_name(kTools, sizeof kTools / sizeof kTools[0], page);
}

std::string capture_stdout(const std::vector<std::string> &argv)
{
    if (argv.empty() || argv_uses_shell(argv))
        return {};
    int fds[2] = {-1, -1};
    if (pipe2(fds, O_CLOEXEC) != 0)
        return {};
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions) != 0) {
        close(fds[0]);
        close(fds[1]);
        return {};
    }
    posix_spawn_file_actions_adddup2(&actions, fds[1], STDOUT_FILENO);
    posix_spawn_file_actions_addclose(&actions, fds[0]);
    posix_spawn_file_actions_addclose(&actions, fds[1]);
    std::vector<char *> ptrs;
    ptrs.reserve(argv.size() + 1);
    for (const std::string &arg : argv)
        ptrs.push_back(const_cast<char *>(arg.c_str()));
    ptrs.push_back(nullptr);
    pid_t pid = 0;
    const int rc = posix_spawnp(&pid, argv[0].c_str(), &actions, nullptr, ptrs.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(fds[1]);
    if (rc != 0) {
        close(fds[0]);
        return {};
    }
    std::string out;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    bool timed_out = false;
    for (;;) {
        const auto now = std::chrono::steady_clock::now();
        int wait_ms = 0;
        if (now < deadline)
            wait_ms = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());
        pollfd slot{};
        slot.fd = fds[0];
        slot.events = POLLIN;
        const int polled = poll(&slot, 1, wait_ms);
        if (polled < 0 && errno == EINTR)
            continue;
        if (polled > 0 && (slot.revents & (POLLIN | POLLHUP)) != 0) {
            char buf[4096];
            const ssize_t n = read(fds[0], buf, sizeof buf);
            if (n > 0) {
                out.append(buf, static_cast<std::size_t>(n));
                if (out.size() > 65536) {
                    out.resize(65536);
                    break;
                }
                continue;
            }
            break;
        }
        if (polled == 0 || now >= deadline) {
            timed_out = true;
            break;
        }
        if (polled < 0)
            break;
    }
    close(fds[0]);
    if (timed_out)
        kill(pid, SIGKILL);
    int status = 0;
    waitpid(pid, &status, 0);
    return out;
}
