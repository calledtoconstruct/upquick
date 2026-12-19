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
    // Interface size: 1, 1.25, 1.6, 2, 3, or 4. Empty when xrandr did not report one.
    std::string scale;
};

// Name is empty when the desktop file should not be shown.
// show_in is the desktop name, such as i3. try_exec is checked when set.
bool desktop_entry_name(const std::string &text, const std::string &show_in, std::string *name);

std::vector<DesktopApp> desktop_apps(const std::string &home, const std::string &data_dirs,
                                     const std::string &show_in);

std::string apps_json(const std::vector<DesktopApp> &apps);

std::vector<std::string> theme_names(const std::string &directory);
std::string themes_json(const std::vector<std::string> &names);

std::vector<std::string> font_choices();
bool font_choice(const std::string &name);
std::string fonts_json();

std::vector<KeyRow> key_rows(const std::string &toml);
std::string keys_json(const std::vector<KeyRow> &rows);

std::vector<ScreenOutput> parse_screens(const std::string &xrandr);
std::string screens_json(const std::vector<ScreenOutput> &outputs);

// show, paired, and connected are bluetoothctl text. Addresses in the JSON are 12 hex digits.
std::string bluetooth_json(const std::string &show, const std::string &paired, const std::string &connected);
bool screen_name_ok(const std::string &name);
std::vector<std::string> xrandr_apply_argv(const std::vector<ScreenOutput> &outputs);

std::string pick_json(const std::string &title, const std::vector<std::string> &rows);
std::string menu_page_json(const std::string &page);

bool menu_page_name(const std::string &page);
bool tool_page_name(const std::string &page);

// Runs argv with posix_spawnp, no shell. Caps the read at 64 KiB and 1 second.
std::string capture_stdout(const std::vector<std::string> &argv);
