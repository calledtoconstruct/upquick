#pragma once

#include "animate/geom.h"
#include "bar/icons.h"
#include "bar/strut.h"
#include "data/battery.h"
#include "data/cpu.h"
#include "data/disk.h"
#include "data/i3.h"
#include "data/memory.h"
#include "data/network.h"
#include "data/theme.h"
#include "data/time.h"
#include "data/volume.h"

#include <string>
#include <vector>

// One painted cell. workspace_name is for the click, not the painted label.
struct ModuleView {
    std::string id;
    std::string icon;
    std::string text;
    std::string icon_color;
    std::string text_color;
    std::string background;
    std::string workspace_name;
    int workspace_index = 0;
};

struct BarRow {
    std::vector<ModuleView> left;
    std::vector<ModuleView> right;
    std::string separator = kSeparator;
    std::string separator_color = kThemeAccent;
    std::string background = kThemeBackground;
    std::string foreground = kThemeForeground;
    std::string accent = kThemeAccent;
    std::string urgent = kThemeUrgent;
    std::string font_family = kThemeFont;
    std::string icon_font_family = kThemeIconFont;
    int font_px = kThemeFontPx;
    int height = kBarHeightPx;
};

struct BarFacts {
    TimeSnapshot time;
    BatterySnapshot battery;
    CpuSnapshot cpu;
    MemorySnapshot memory;
    DiskSnapshot disk;
    NetworkSnapshot network;
    VolumeSnapshot volume;
    I3Snapshot i3;
    ThemeSnapshot theme;
    // True until a sample says the adapter or a connected output is missing.
    bool bluetooth_available = true;
    bool monitors_available = true;
    bool weather_available = false;
    std::string weather_text;
    // The screen this bar is pinned to. Empty keeps the focused screen's chips.
    std::string screen;
    // Desk mode from the screens snapshot. list paints the i3 number.
    // Empty and every other mode paint the station digit.
    std::string desk_mode;
    // First i3 number for this pinned screen, and how many stations it owns.
    // base 0 keeps the row to workspaces i3 has already created.
    int desk_base = 0;
    int desk_count = 10;
};

// Primary outputs come first. Together and Each use index * 10 + 1.
// One list uses the running total of each screen's count. A missing count is 10.
struct DeskPlace {
    int base = 0;
    int count = 10;
};

DeskPlace desk_place_for_screen(const std::string &screens, const std::string &screen);

struct ClickResult {
    bool command = false;
    std::string id;
};

enum class PressKind { None, Close, Command, Surface };

// close is independent of kind so a command can also dismiss an open card.
struct PressResult {
    PressKind kind = PressKind::None;
    std::string id;
    bool close = false;
};

// The dock calls these. Card modules do nothing while no plugin is loaded.
class BarActions {
public:
    virtual ~BarActions() = default;
    virtual void run_command(const std::string &id) = 0;
    virtual void focus_workspace(const std::string &name, int index) = 0;
    virtual void scroll_workspace(int direction) = 0;
    virtual void scroll_volume(int direction) = 0;
    virtual void close_popup() = 0;
    virtual void modules_painted(const std::vector<ModuleSpan> &) {}
    // False keeps today's click: card slots do nothing, battery and memory only close.
    virtual bool slot_loaded(const std::string &) { return false; }
    virtual void activate_slot(const std::string &) {}
};

std::string weather_label(bool available, const std::string &text);
// Left to right across the right side of the bar. An empty request uses this
// order. Named items move, and any item left out stays, in this order, after
// the ones that were named.
std::vector<std::string> builtin_plugin_order();
std::vector<std::string> parse_plugin_order(const std::string &text);
std::vector<std::string> resolve_plugin_order(const std::vector<std::string> &requested);
std::vector<std::string> plugin_order_from_paths(const std::string &user_path,
                                                 const std::string &system_path);
std::vector<std::string> load_plugin_order();
// together, each, or list. A missing or unknown mode is together.
std::string desk_mode_from_screens(const std::string &screens);
// An empty pin takes the menu and pick files. A pin on the focused output takes them.
// When that output is empty, only the bar holding the unsuffixed lock takes them.
bool bar_takes_session_signal(const std::string &pin, const std::string &focused_output, bool holds_primary);
BarRow build_bar_row(const BarFacts &facts, const std::vector<std::string> &plugin_order = {});
ClickResult module_click(const std::string &id);
PressResult module_press(const std::string &id, bool slot_loaded = false);
