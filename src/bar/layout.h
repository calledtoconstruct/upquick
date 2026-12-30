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
    bool desk_editing = false;
    std::string desk_mode;
    int desk_base = 0;
    std::vector<int> desk_split;
    std::string desk_names[100];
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
    bool bluetooth_available = true;
    bool monitors_available = true;
    bool weather_available = false;
    std::string weather_text;
    std::string screen;
    std::string desk_mode;
    std::string desk_names[100];
    int desk_base = 0;
    int desk_count = 10;
    bool desk_editing = false;
    std::vector<int> desk_split;
};

struct DeskPlace {
    int base = 0;
    int count = 10;
};

DeskPlace desk_place_for_screen(const std::string &screens, const std::string &screen);

inline std::string canonical_desk_mode(const std::string &saved)
{
    if (saved == "single" || saved == "list")
        return "single";
    return "separate";
}

std::string chip_label(int station, const std::string &name);

struct DeskNameDraft {
    int station = 0;
    std::string text;
};

void desk_name_select(DeskNameDraft *draft, int station, const std::string &saved_name);

std::string desk_name_enter(DeskNameDraft *draft);

struct DeskEnterAction {
    bool save = false;
    bool leave = false;
};

DeskEnterAction desk_enter_action(bool auto_repeat);

struct DeskTabAction {
    bool save = false;
    bool advance = false;
};

DeskTabAction desk_tab_action(bool auto_repeat);

inline int desk_shown_number(const std::string &mode, int base, int index)
{
    if (index < 1)
        return 0;
    if (canonical_desk_mode(mode) == "single")
        return index;
    if (base >= 1 && index >= base)
        return index - base + 1;
    return ((index - 1) % 10) + 1;
}

int desk_group_number(const std::string &mode, const std::vector<int> &split, int index);

// One space on each side. Two spaces ran the chips over the status icons.
inline int desk_chip_width(int text_width, int space_width)
{
    if (text_width < 0)
        text_width = 0;
    if (space_width < 1)
        space_width = 1;
    return space_width * 2 + text_width;
}

std::vector<int> equal_split(int outputs);
std::vector<int> shift_divider(const std::vector<int> &counts, int index, int left);
bool gesture_enters_edit(int presses, int elapsed_ms, bool moved, bool same_chip);

int next_desk_workspace(const std::vector<ModuleView> &modules, int selected_index);

enum class DeskFocusKind { None, Chip, Divider };

struct DeskFocus {
    DeskFocusKind kind = DeskFocusKind::None;
    int index = 0;
};

DeskFocus next_desk_focus(const std::vector<ModuleView> &modules, DeskFocus current);

std::vector<int> desk_split_from_row(const std::vector<ModuleView> &modules);

int desk_divider_nudge(const std::vector<int> &counts, int divider_index, int direction);

enum class WorkspacePress { Show, Edit, Naming };

WorkspacePress workspace_press_result(bool editing, bool gesture);

enum class DeskChipFrame { None, Editing, Naming };

// Naming wins, including before the other bars have seen the editing file.
inline DeskChipFrame desk_chip_frame(bool editing, bool naming)
{
    if (naming)
        return DeskChipFrame::Naming;
    if (editing)
        return DeskChipFrame::Editing;
    return DeskChipFrame::None;
}

struct DeskPaintRect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

std::vector<DeskPaintRect> desk_chip_marks(DeskChipFrame frame, int x, int width, int height, int text_width,
                                           bool caret_on = true);

inline bool desk_caret_visible(int elapsed_ms, int period_ms)
{
    if (period_ms < 2)
        return true;
    const int half = period_ms / 2;
    if (half < 1)
        return true;
    if (elapsed_ms < 0)
        elapsed_ms = 0;
    return ((elapsed_ms / half) % 2) == 0;
}

inline std::string desk_mark_color(bool filled, const std::string &accent, const std::string &background)
{
    return filled ? background : accent;
}

enum class DeskPointer { Arrow, Split };

inline DeskPointer desk_pointer(const std::string &module_id, bool dragging)
{
    if (dragging || module_id == "desk-divider")
        return DeskPointer::Split;
    return DeskPointer::Arrow;
}
bool desk_editing_from_screens(const std::string &screens);
std::string desk_edit_owner(const std::string &file);
std::vector<int> desk_split_from_screens(const std::string &screens);
std::string mix_hex(const std::string &color, const std::string &toward, int toward_percent);
void desk_names_from_screens(const std::string &screens, std::string names[100]);

struct ClickResult {
    bool command = false;
    std::string id;
};

enum class PressKind { None, Close, Command, Surface };

struct PressResult {
    PressKind kind = PressKind::None;
    std::string id;
    bool close = false;
};

class BarActions {
public:
    virtual ~BarActions() = default;
    virtual void run_command(const std::string &id) = 0;
    virtual void focus_workspace(const std::string &name, int index) = 0;
    virtual void scroll_workspace(int direction) = 0;
    virtual void scroll_volume(int direction) = 0;
    virtual void close_popup() = 0;
    virtual void modules_painted(const std::vector<ModuleSpan> &) {}
    virtual bool slot_loaded(const std::string &) { return false; }
    virtual void activate_slot(const std::string &) {}
    virtual void begin_desk_edit() {}
    virtual void claim_desk_keyboard() {}
    virtual void end_desk_edit() {}
    virtual void rename_desk(int station, const std::string &text)
    {
        (void)station;
        (void)text;
    }
    virtual void preview_divider(int index, int left, bool commit)
    {
        (void)index;
        (void)left;
        (void)commit;
    }
};

std::string weather_label(bool available, const std::string &text);
std::vector<std::string> builtin_plugin_order();
std::vector<std::string> parse_plugin_order(const std::string &text);
std::vector<std::string> resolve_plugin_order(const std::vector<std::string> &requested);
std::vector<std::string> plugin_order_from_paths(const std::string &user_path,
                                                 const std::string &system_path);
std::vector<std::string> load_plugin_order();
struct FileTextCache {
    bool have = false;
    std::string path;
    bool present = false;
    unsigned long long device = 0;
    unsigned long long inode = 0;
    long long size = 0;
    long long mtime_sec = 0;
    long mtime_nsec = 0;
    int reads = 0;
    std::string text;
};
std::string cached_file_text(const std::string &path, FileTextCache *cache, std::size_t max_bytes);
std::string desk_mode_from_screens(const std::string &screens);
// An empty pin takes the menu and pick files. A pin on the focused output takes them.
// When that output is empty, only the bar holding the unsuffixed lock takes them.
bool bar_takes_session_signal(const std::string &pin, const std::string &focused_output, bool holds_primary);
int desk_showing_index(const std::string &pin, const std::vector<I3Workspace> &workspaces);
BarRow build_bar_row(const BarFacts &facts, const std::vector<std::string> &plugin_order = {});
ClickResult module_click(const std::string &id);
PressResult module_press(const std::string &id, bool slot_loaded = false);
bool displays_name_card(bool sheet_open, bool output_on);
bool displays_sheet_open(const std::string &body, bool owner_alive);
