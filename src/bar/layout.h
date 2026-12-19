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
    // True while desk-editing contains 1. Scroll does nothing, and a chip click names.
    bool desk_editing = false;
    // Stations 1 through 9. Index 0 is unused. Selecting a chip seeds the draft from this.
    std::string desk_names[10];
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
    // separate or single. list paints as single. together, each, empty, and unknown paint as separate.
    std::string desk_mode;
    // Stations 1 through 9. Index 0 is unused. The same name is used on every screen.
    std::string desk_names[10];
    // First i3 number for this pinned screen, and how many stations it owns.
    // base 0 keeps the row to workspaces i3 has already created.
    int desk_base = 0;
    int desk_count = 9;
    // True when the screens snapshot says editing. Single then paints every number.
    bool desk_editing = false;
    // One count per output. Single edit mode draws a divider between these groups.
    std::vector<int> desk_split;
};

// Primary outputs come first. Separate uses index * 10 + 1 and count 9.
// Single uses that output's split count, starting after the earlier outputs.
struct DeskPlace {
    int base = 0;
    int count = 9;
};

DeskPlace desk_place_for_screen(const std::string &screens, const std::string &screen);

// separate, or single when the text is single or the old list mode.
// together, each, empty, and unknown stay separate.
inline std::string canonical_desk_mode(const std::string &saved)
{
    if (saved == "single" || saved == "list")
        return "single";
    return "separate";
}

// "3", or "3 Mail" when the name is not empty.
std::string chip_label(int station, const std::string &name);

// The chip selected for a name, and the text that chip is showing.
struct DeskNameDraft {
    int station = 0;
    std::string text;
};

// Selecting a station seeds the draft from that number's saved name.
void desk_name_select(DeskNameDraft *draft, int station, const std::string &saved_name);

// Enter trims the draft and returns the text to save. Empty text clears.
// The draft keeps the trimmed text so the chip still shows it.
std::string desk_name_enter(DeskNameDraft *draft);

// Even split. Base is 9 / n, and the first 9 % n outputs get one extra.
// A tenth output is 0. Fewer than one output is empty.
std::vector<int> equal_split(int outputs);
// Moves the divider at index. left is the new size of the group on its left.
// The two groups that share it stay at least 1. Every other group stays put.
std::vector<int> shift_divider(const std::vector<int> &counts, int index, int left);
// A second press at or under 400ms on the same chip, or one press held at least 500ms.
// Either one has to stay on that chip. A drag is not a hold.
bool gesture_enters_edit(int presses, int elapsed_ms, bool moved, bool same_chip);

enum class WorkspacePress { Show, Edit, Naming };

// Edit when the gesture matches and the bar is not already editing.
// Naming when it is already editing. Show is an ordinary click.
WorkspacePress workspace_press_result(bool editing, bool gesture);

// None is a normal chip. Editing is every other chip while names can change.
// Naming is the chip that currently has the keyboard.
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

// One filled rectangle. The bar paints these on top of a workspace chip.
struct DeskPaintRect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

// Editing is a 2px underline. Naming is a 2px inset box plus a caret after the text.
// text_width is the painted label width. The caret stays inside the chip.
std::vector<DeskPaintRect> desk_chip_marks(DeskChipFrame frame, int x, int width, int height, int text_width);

// Accent on an empty chip. The bar background on a filled chip, so the mark stays visible.
inline std::string desk_mark_color(bool filled, const std::string &accent, const std::string &background)
{
    return filled ? background : accent;
}

// Arrow everywhere else. Split on the divider, and for the whole drag.
enum class DeskPointer { Arrow, Split };

inline DeskPointer desk_pointer(const std::string &module_id, bool dragging)
{
    if (dragging || module_id == "desk-divider")
        return DeskPointer::Split;
    return DeskPointer::Arrow;
}
// True when the screens snapshot contains "editing": true.
bool desk_editing_from_screens(const std::string &screens);
// The output named on the second line of desk-editing. Empty when that line is missing.
std::string desk_edit_owner(const std::string &file);
// The snapshot's split array. Empty when that array is missing.
std::vector<int> desk_split_from_screens(const std::string &screens);
// Blends each channel of color toward the other color. Rounds half up.
std::string mix_hex(const std::string &color, const std::string &toward, int toward_percent);
// Copies names for stations 1 through 9 from the screens snapshot. Index 0 stays empty.
void desk_names_from_screens(const std::string &screens, std::string names[10]);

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
    // The bar that saw the gesture. Other bars only notice the file.
    virtual void begin_desk_edit() {}
    // The bar that was clicked. Other bars release the keyboard when they see this.
    virtual void claim_desk_keyboard() {}
    virtual void end_desk_edit() {}
    virtual void rename_desk(int station, const std::string &text)
    {
        (void)station;
        (void)text;
    }
    // commit false previews. commit true spawns the split.
    virtual void preview_divider(int index, int left, bool commit)
    {
        (void)index;
        (void)left;
        (void)commit;
    }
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
// separate or single. together, each, empty, and unknown read as separate. list reads as single.
std::string desk_mode_from_screens(const std::string &screens);
// An empty pin takes the menu and pick files. A pin on the focused output takes them.
// When that output is empty, only the bar holding the unsuffixed lock takes them.
bool bar_takes_session_signal(const std::string &pin, const std::string &focused_output, bool holds_primary);
BarRow build_bar_row(const BarFacts &facts, const std::vector<std::string> &plugin_order = {});
ClickResult module_click(const std::string &id);
PressResult module_press(const std::string &id, bool slot_loaded = false);
