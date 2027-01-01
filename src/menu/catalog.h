#pragma once

#include <string>
#include <vector>

struct DesktopApp {
    std::string id;
    std::string name;
};

struct KeyRow {
    std::string keys;
    std::string desc;
};

struct ScreenOutput {
    std::string name;
    bool primary = false;
    bool enabled = true;
    std::string mode;
    int width = 0;
    int height = 0;
    int x = 0;
    int y = 0;
    std::string scale;
};

bool desktop_entry_name(const std::string &text, const std::string &show_in, std::string *name);

std::vector<DesktopApp> desktop_apps(const std::string &home, const std::string &data_dirs,
                                     const std::string &show_in);

std::string apps_json(const std::vector<DesktopApp> &apps);

std::vector<std::string> theme_names(const std::string &directory);
std::string themes_json(const std::vector<std::string> &names);

struct MenuCatalogCache {
    int app_builds = 0;
    int theme_builds = 0;
    int key_builds = 0;
    std::string app_stamp;
    std::string app_json;
    std::string app_home;
    std::string app_dirs;
    std::string app_show;
    std::vector<std::string> try_exec;
    std::vector<char> try_ok;
    std::string theme_stamp;
    std::string theme_json;
    std::string key_path;
    std::string key_override_path;
    std::string key_text;
    std::string key_json;
    bool key_have = false;
    bool key_present = false;
    bool key_override_present = false;
    unsigned long long key_device = 0;
    unsigned long long key_inode = 0;
    long long key_size = 0;
    long long key_mtime_sec = 0;
    long key_mtime_nsec = 0;
    unsigned long long key_override_device = 0;
    unsigned long long key_override_inode = 0;
    long long key_override_size = 0;
    long long key_override_mtime_sec = 0;
    long key_override_mtime_nsec = 0;
};
std::string cached_apps_json(const std::string &home, const std::string &data_dirs, const std::string &show_in,
                             MenuCatalogCache *cache);
std::string cached_themes_json(const std::string &system_dir, const std::string &user_dir, MenuCatalogCache *cache);
std::string cached_keys_json(const std::string &path, MenuCatalogCache *cache);
std::string cached_keys_json(const std::string &path, const std::string &override_path, MenuCatalogCache *cache);

bool font_choice(const std::string &name);
std::string fonts_json();

std::vector<KeyRow> key_rows(const std::string &toml);
std::string keys_json(const std::vector<KeyRow> &rows);

std::vector<ScreenOutput> parse_screens(const std::string &xrandr);
std::string screens_json(const std::vector<ScreenOutput> &outputs);

std::string bluetooth_json(const std::string &show, const std::string &paired, const std::string &connected);
bool bluetooth_sample_now(bool holds_primary, bool newly_primary, bool shared_present);
bool screen_name_ok(const std::string &name);

std::string pick_json(const std::string &title, const std::vector<std::string> &rows);
std::string menu_page_json(const std::string &page);

bool menu_page_name(const std::string &page);
bool tool_page_name(const std::string &page);

// Runs argv with posix_spawnp, no shell. Caps the read at 64 KiB and 5 seconds.
// A timeout returns empty rather than a partial read.
std::string capture_stdout(const std::vector<std::string> &argv);
std::vector<std::string> capture_stdout_all(const std::vector<std::vector<std::string>> &commands);
