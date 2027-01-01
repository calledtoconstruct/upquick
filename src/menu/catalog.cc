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

const char *kTools[] = {"power", "lock", "monitors", "notifications", "clipboard", "ai-usage", "bar-order", "bluetooth"};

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

std::string file_stamp(const std::string &path)
{
    struct stat st {};
    if (stat(path.c_str(), &st) != 0)
        return path + " missing\n";
    return path + " " + std::to_string(static_cast<unsigned long long>(st.st_dev)) + " "
        + std::to_string(static_cast<unsigned long long>(st.st_ino)) + " " + std::to_string(st.st_size) + " "
        + std::to_string(static_cast<long long>(st.st_mtim.tv_sec)) + " " + std::to_string(st.st_mtim.tv_nsec) + "\n";
}

void note_desktop_dir(const std::string &directory, std::vector<std::string> *rows)
{
    if (rows == nullptr || directory.empty())
        return;
    DIR *listing = opendir(directory.c_str());
    if (listing == nullptr) {
        rows->push_back(directory + " missing\n");
        return;
    }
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
        rows->push_back(file_stamp(directory + "/" + file));
    }
    closedir(listing);
}

std::string apps_stamp(const std::string &home, const std::string &data_dirs)
{
    std::vector<std::string> rows;
    if (!home.empty())
        note_desktop_dir(home + "/.local/share/applications", &rows);
    std::string dirs = data_dirs;
    if (dirs.empty())
        dirs = "/usr/local/share:/usr/share";
    std::string dir;
    for (std::size_t i = 0; i <= dirs.size(); ++i) {
        if (i == dirs.size() || dirs[i] == ':') {
            if (!dir.empty())
                note_desktop_dir(dir + "/applications", &rows);
            dir.clear();
        } else {
            dir.push_back(dirs[i]);
        }
    }
    std::sort(rows.begin(), rows.end());
    std::string stamp;
    for (const std::string &row : rows)
        stamp += row;
    return stamp;
}

std::string try_exec_token(const std::string &text)
{
    bool in_entry = false;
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
        if (trim(row.substr(0, eq)) == "TryExec")
            return trim(row.substr(eq + 1));
    }
    return {};
}

void note_try_exec_dir(const std::string &directory, std::vector<std::string> *tokens, std::vector<char> *ok)
{
    if (tokens == nullptr || ok == nullptr || directory.empty())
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
        const std::string token = try_exec_token(read_limited(directory + "/" + file, 256 * 1024));
        if (token.empty())
            continue;
        tokens->push_back(token);
        ok->push_back(try_exec_ok(token) ? 1 : 0);
    }
    closedir(listing);
}

void collect_try_exec(const std::string &home, const std::string &data_dirs, std::vector<std::string> *tokens,
                      std::vector<char> *ok)
{
    tokens->clear();
    ok->clear();
    if (!home.empty())
        note_try_exec_dir(home + "/.local/share/applications", tokens, ok);
    std::string dirs = data_dirs;
    if (dirs.empty())
        dirs = "/usr/local/share:/usr/share";
    std::string dir;
    for (std::size_t i = 0; i <= dirs.size(); ++i) {
        if (i == dirs.size() || dirs[i] == ':') {
            if (!dir.empty())
                note_try_exec_dir(dir + "/applications", tokens, ok);
            dir.clear();
        } else {
            dir.push_back(dirs[i]);
        }
    }
}

bool try_exec_still_matches(const MenuCatalogCache &cache)
{
    if (cache.try_exec.size() != cache.try_ok.size())
        return false;
    for (std::size_t i = 0; i < cache.try_exec.size(); ++i) {
        const char now = try_exec_ok(cache.try_exec[i]) ? 1 : 0;
        if (now != cache.try_ok[i])
            return false;
    }
    return true;
}

std::string theme_dir_stamp(const std::string &directory)
{
    std::vector<std::string> names = theme_names(directory);
    std::string stamp = directory + "\n";
    for (const std::string &name : names)
        stamp += name + "\n";
    return stamp;
}

}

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

bool quoted_field(const std::string &row, const char *field, std::string *out)
{
    const auto at = row.find(std::string(field) + " =");
    if (at == std::string::npos)
        return false;
    const auto quote = row.find('"', at);
    if (quote == std::string::npos)
        return false;
    const auto close = row.find('"', quote + 1);
    if (close == std::string::npos)
        return false;
    *out = row.substr(quote + 1, close - quote - 1);
    return true;
}

void apply_key_overrides(std::vector<KeyRow> *rows, const std::string &toml)
{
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
        const std::string keys = row.substr(1, end - 1);
        if (keys.empty())
            continue;
        std::string command;
        const bool have_command = quoted_field(row, "command", &command);
        std::string desc;
        quoted_field(row, "desc", &desc);
        if (have_command && command.empty()) {
            rows->erase(std::remove_if(rows->begin(), rows->end(),
                                       [&](const KeyRow &item) { return item.keys == keys; }),
                        rows->end());
            continue;
        }
        if (desc.empty())
            continue;
        bool replaced = false;
        for (KeyRow &item : *rows) {
            if (item.keys == keys) {
                item.desc = desc;
                replaced = true;
            }
        }
        if (!replaced) {
            KeyRow item;
            item.keys = keys;
            item.desc = desc;
            rows->push_back(std::move(item));
        }
    }
}

std::string read_key_file(const std::string &path, bool *present)
{
    struct stat st {};
    *present = !path.empty() && stat(path.c_str(), &st) == 0;
    if (!*present)
        return {};
    std::ifstream input(path);
    std::string toml;
    if (input)
        toml.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    if (toml.size() > 256 * 1024)
        toml.resize(256 * 1024);
    return toml;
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

std::string cached_apps_json(const std::string &home, const std::string &data_dirs, const std::string &show_in,
                             MenuCatalogCache *cache)
{
    const std::string stamp = apps_stamp(home, data_dirs);
    if (cache != nullptr && cache->app_builds > 0 && cache->app_home == home && cache->app_dirs == data_dirs
        && cache->app_show == show_in && cache->app_stamp == stamp && try_exec_still_matches(*cache))
        return cache->app_json;
    const std::string json = apps_json(desktop_apps(home, data_dirs, show_in));
    if (cache != nullptr) {
        cache->app_builds += 1;
        cache->app_home = home;
        cache->app_dirs = data_dirs;
        cache->app_show = show_in;
        cache->app_stamp = stamp;
        cache->app_json = json;
        collect_try_exec(home, data_dirs, &cache->try_exec, &cache->try_ok);
    }
    return json;
}

std::string cached_themes_json(const std::string &system_dir, const std::string &user_dir, MenuCatalogCache *cache)
{
    const std::string stamp = theme_dir_stamp(system_dir) + theme_dir_stamp(user_dir);
    if (cache != nullptr && cache->theme_builds > 0 && cache->theme_stamp == stamp)
        return cache->theme_json;
    std::vector<std::string> themes = theme_names(system_dir);
    if (!user_dir.empty()) {
        const std::vector<std::string> extra = theme_names(user_dir);
        for (const std::string &name : extra) {
            bool seen = false;
            for (const std::string &have : themes) {
                if (have == name)
                    seen = true;
            }
            if (!seen)
                themes.push_back(name);
        }
        std::sort(themes.begin(), themes.end());
    }
    const std::string json = themes_json(themes);
    if (cache != nullptr) {
        cache->theme_builds += 1;
        cache->theme_stamp = stamp;
        cache->theme_json = json;
    }
    return json;
}

std::string cached_keys_json(const std::string &path, MenuCatalogCache *cache)
{
    return cached_keys_json(path, std::string(), cache);
}

std::string cached_keys_json(const std::string &path, const std::string &override_path, MenuCatalogCache *cache)
{
    struct stat st {};
    struct stat override_st {};
    const bool present = !path.empty() && stat(path.c_str(), &st) == 0;
    const bool override_present = !override_path.empty() && stat(override_path.c_str(), &override_st) == 0;
    const bool same_base = cache != nullptr && cache->key_have && cache->key_path == path
        && cache->key_override_path == override_path && cache->key_present == present
        && cache->key_override_present == override_present
        && (!present
            || (cache->key_device == static_cast<unsigned long long>(st.st_dev)
                && cache->key_inode == static_cast<unsigned long long>(st.st_ino)
                && cache->key_size == static_cast<long long>(st.st_size)
                && cache->key_mtime_sec == static_cast<long long>(st.st_mtim.tv_sec)
                && cache->key_mtime_nsec == st.st_mtim.tv_nsec))
        && (!override_present
            || (cache->key_override_device == static_cast<unsigned long long>(override_st.st_dev)
                && cache->key_override_inode == static_cast<unsigned long long>(override_st.st_ino)
                && cache->key_override_size == static_cast<long long>(override_st.st_size)
                && cache->key_override_mtime_sec == static_cast<long long>(override_st.st_mtim.tv_sec)
                && cache->key_override_mtime_nsec == override_st.st_mtim.tv_nsec));
    if (same_base)
        return cache->key_json;
    bool ignored = false;
    const std::string toml = read_key_file(path, &ignored);
    std::vector<KeyRow> rows = key_rows(toml);
    if (override_present) {
        const std::string overrides = read_key_file(override_path, &ignored);
        apply_key_overrides(&rows, overrides);
    }
    const std::string json = keys_json(rows);
    if (cache != nullptr) {
        cache->key_builds += 1;
        cache->key_have = true;
        cache->key_path = path;
        cache->key_override_path = override_path;
        cache->key_present = present;
        cache->key_override_present = override_present;
        cache->key_device = present ? static_cast<unsigned long long>(st.st_dev) : 0;
        cache->key_inode = present ? static_cast<unsigned long long>(st.st_ino) : 0;
        cache->key_size = present ? static_cast<long long>(st.st_size) : 0;
        cache->key_mtime_sec = present ? static_cast<long long>(st.st_mtim.tv_sec) : 0;
        cache->key_mtime_nsec = present ? st.st_mtim.tv_nsec : 0;
        cache->key_override_device = override_present ? static_cast<unsigned long long>(override_st.st_dev) : 0;
        cache->key_override_inode = override_present ? static_cast<unsigned long long>(override_st.st_ino) : 0;
        cache->key_override_size = override_present ? static_cast<long long>(override_st.st_size) : 0;
        cache->key_override_mtime_sec = override_present ? static_cast<long long>(override_st.st_mtim.tv_sec) : 0;
        cache->key_override_mtime_nsec = override_present ? override_st.st_mtim.tv_nsec : 0;
        cache->key_text = toml;
        cache->key_json = json;
    }
    return json;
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
                || width <= 0 || height <= 0) {
                output.enabled = false;
                outputs.push_back(std::move(output));
                current = static_cast<int>(outputs.size()) - 1;
                continue;
            }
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

}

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

std::vector<std::string> capture_stdout_all(const std::vector<std::vector<std::string>> &commands)
{
    struct Job {
        pid_t pid = 0;
        int fd = -1;
        std::string out;
        bool started = false;
        bool done = false;
        bool timed_out = false;
        std::chrono::steady_clock::time_point deadline{};
    };
    std::vector<Job> jobs(commands.size());
    std::vector<std::string> results(commands.size());
    for (std::size_t i = 0; i < commands.size(); ++i) {
        const std::vector<std::string> &argv = commands[i];
        if (argv.empty() || argv_uses_shell(argv)) {
            jobs[i].done = true;
            continue;
        }
        int fds[2] = {-1, -1};
        if (pipe2(fds, O_CLOEXEC) != 0) {
            jobs[i].done = true;
            continue;
        }
        posix_spawn_file_actions_t actions;
        if (posix_spawn_file_actions_init(&actions) != 0) {
            close(fds[0]);
            close(fds[1]);
            jobs[i].done = true;
            continue;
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
            jobs[i].done = true;
            continue;
        }
        jobs[i].pid = pid;
        jobs[i].fd = fds[0];
        jobs[i].started = true;
        jobs[i].deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    }
    for (;;) {
        bool pending = false;
        for (const Job &job : jobs) {
            if (!job.done)
                pending = true;
        }
        if (!pending)
            break;
        const auto now = std::chrono::steady_clock::now();
        int wait_ms = 0;
        std::vector<pollfd> slots;
        std::vector<std::size_t> index;
        for (std::size_t i = 0; i < jobs.size(); ++i) {
            Job &job = jobs[i];
            if (job.done)
                continue;
            if (now >= job.deadline) {
                job.timed_out = true;
                job.done = true;
                if (job.fd >= 0) {
                    close(job.fd);
                    job.fd = -1;
                }
                if (job.started)
                    kill(job.pid, SIGKILL);
                continue;
            }
            const int left = static_cast<int>(
                std::chrono::duration_cast<std::chrono::milliseconds>(job.deadline - now).count());
            if (slots.empty() || left < wait_ms)
                wait_ms = left;
            pollfd slot{};
            slot.fd = job.fd;
            slot.events = POLLIN;
            slots.push_back(slot);
            index.push_back(i);
        }
        if (slots.empty())
            continue;
        const int polled = poll(slots.data(), static_cast<nfds_t>(slots.size()), wait_ms);
        if (polled < 0 && errno == EINTR)
            continue;
        if (polled < 0)
            break;
        for (std::size_t s = 0; s < slots.size(); ++s) {
            Job &job = jobs[index[s]];
            if (job.done || job.fd < 0)
                continue;
            if ((slots[s].revents & (POLLIN | POLLHUP | POLLERR)) == 0)
                continue;
            char buf[4096];
            const ssize_t n = read(job.fd, buf, sizeof buf);
            if (n > 0) {
                job.out.append(buf, static_cast<std::size_t>(n));
                if (job.out.size() > 65536) {
                    job.out.resize(65536);
                    close(job.fd);
                    job.fd = -1;
                    job.done = true;
                }
                continue;
            }
            close(job.fd);
            job.fd = -1;
            job.done = true;
        }
    }
    for (std::size_t i = 0; i < jobs.size(); ++i) {
        Job &job = jobs[i];
        if (job.fd >= 0) {
            close(job.fd);
            job.fd = -1;
        }
        if (!job.started)
            continue;
        if (!job.done) {
            job.timed_out = true;
            kill(job.pid, SIGKILL);
        }
        int status = 0;
        waitpid(job.pid, &status, 0);
        if (!job.timed_out)
            results[i] = job.out;
    }
    return results;
}

std::string capture_stdout(const std::vector<std::string> &argv)
{
    const std::vector<std::string> got = capture_stdout_all({argv});
    if (got.empty())
        return {};
    return got.front();
}

bool bluetooth_sample_now(bool holds_primary, bool newly_primary, bool shared_present)
{
    return holds_primary || newly_primary || !shared_present;
}
