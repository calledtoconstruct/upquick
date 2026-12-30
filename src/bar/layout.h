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
    // separate or single. The shown chip number is local in separate and the i3 number in single.
    std::string desk_mode;
    // First i3 number on this bar. Separate labels are index - base + 1.
    int desk_base = 0;
    // One count per output. Separate edit uses this to renumber each group from 1.
    std::vector<int> desk_split;
    // i3 workspace numbers. A name stays on that number in both modes.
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
    // True until a sample says the adapter or a connected output is missing.
    bool bluetooth_available = true;
    bool monitors_available = true;
    bool weather_available = false;
    std::string weather_text;
    // The screen this bar is pinned to. Empty keeps the focused screen's chips.
    std::string screen;
    // separate or single. list paints as single. together, each, empty, and unknown paint as separate.
    std::string desk_mode;
    // i3 workspace numbers. A name stays on that number in both modes.
    std::string desk_names[100];
    // First i3 number for this pinned screen, and how many stations it owns.
    // base 0 keeps the row to workspaces i3 has already created.
    int desk_base = 0;
    int desk_count = 10;
    // True when the screens snapshot says editing. Single then paints every number.
    bool desk_editing = false;
    // One count per output. Single edit mode draws a divider between these groups.
    std::vector<int> desk_split;
};

// Primary outputs come first. Both modes share one pool: 10 on one monitor,
// 20 when there are two or more, divided across the screens.
struct DeskPlace {
    int base = 0;
    int count = 10;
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

struct DeskEnterAction {
    bool save = false;
    bool leave = false;
};

// A real Enter saves the label and leaves edit mode. A key repeat does neither.
DeskEnterAction desk_enter_action(bool auto_repeat);

struct DeskTabAction {
    bool save = false;
    bool advance = false;
};

// A real Tab saves the label and moves to the next chip. A key repeat does neither.
DeskTabAction desk_tab_action(bool auto_repeat);

// Separate prints 1 through this screen's count. Single prints the i3 number.
// An unpinned separate bar falls back to the block-of-ten digit.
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

// Single prints the i3 number. Separate prints the chip's place in its group.
// A missing split, or an index outside the split, returns 0.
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

// Even split of the pool. The first pool % n outputs get one extra.
// A screen past the pool gets 0. Fewer than one output is empty.
std::vector<int> equal_split(int outputs);
// Moves the divider at index. left is the new size of the group on its left.
// The two groups that share it stay at least 1. Every other group stays put.
std::vector<int> shift_divider(const std::vector<int> &counts, int index, int left);
// A second press at or under 400ms on the same chip, or one press held at least 500ms.
// Either one has to stay on that chip. A drag is not a hold.
bool gesture_enters_edit(int presses, int elapsed_ms, bool moved, bool same_chip);

// The next workspace chip after selected_index, wrapping. Dividers are not chips. 0 when there is none.
int next_desk_workspace(const std::vector<ModuleView> &modules, int selected_index);

enum class DeskFocusKind { None, Chip, Divider };

// The chip or divider that currently has the keyboard in edit mode.
struct DeskFocus {
    DeskFocusKind kind = DeskFocusKind::None;
    int index = 0;
};

// The next chip or divider after current, wrapping. A missing selection starts at the first stop.
DeskFocus next_desk_focus(const std::vector<ModuleView> &modules, DeskFocus current);

// Group sizes from the painted Single edit row. Each divider ends a group.
std::vector<int> desk_split_from_row(const std::vector<ModuleView> &modules);

// Left is -1 and Right is 1. Returns the new size of the group on the left of that divider.
// A group stays at least 1. A missing divider returns 0.
int desk_divider_nudge(const std::vector<int> &counts, int divider_index, int direction);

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
// caret_on is the blink phase. The box stays while the caret hides.
std::vector<DeskPaintRect> desk_chip_marks(DeskChipFrame frame, int x, int width, int height, int text_width,
                                           bool caret_on = true);

// The caret is on for the first half of the flash period, then off, then on again.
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
// Copies names for workspace numbers 1 through 99 from the screens snapshot.
void desk_names_from_screens(const std::string &screens, std::string names[100]);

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
// Remembers one file's text until its device, inode, size, or modification time changes.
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
// separate or single. together, each, empty, and unknown read as separate. list reads as single.
std::string desk_mode_from_screens(const std::string &screens);
// An empty pin takes the menu and pick files. A pin on the focused output takes them.
// When that output is empty, only the bar holding the unsuffixed lock takes them.
bool bar_takes_session_signal(const std::string &pin, const std::string &focused_output, bool holds_primary);
// The workspace this screen is showing. Focused wins, otherwise the visible one. 0 when none.
int desk_showing_index(const std::string &pin, const std::vector<I3Workspace> &workspaces);
BarRow build_bar_row(const BarFacts &facts, const std::vector<std::string> &plugin_order = {});
ClickResult module_click(const std::string &id);
PressResult module_press(const std::string &id, bool slot_loaded = false);
// True only while the Displays card is open and this output is on.
bool displays_name_card(bool sheet_open, bool output_on);
// True only when the runtime flag names a live owner pid.
bool displays_sheet_open(const std::string &body, bool owner_alive);
