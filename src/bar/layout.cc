#include "bar/layout.h"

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
    return id == "date" || id == "volume" || id == "weather" || id == "world-clock" || id == "battery";
}

} // namespace

std::string weather_label(bool available, const std::string &text)
{
    if (!available || text.empty())
        return kLabelUnavailable;
    return text;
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

BarRow build_bar_row(const BarFacts &facts)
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
        for (const I3Workspace &workspace : ordered) {
            ModuleView module;
            module.id = "workspace";
            module.text = std::to_string(workspace.index);
            module.workspace_name = workspace.name;
            module.workspace_index = workspace.index;
            if (workspace.focused) {
                module.background = row.accent;
                module.text_color = row.background;
            } else if (workspace.urgent) {
                module.background = row.urgent;
                module.text_color = row.background;
            } else {
                module.text_color = row.foreground;
            }
            row.left.push_back(module);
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

    const std::string cpu_text = cpu_label(facts.cpu);
    row.right.push_back(plain("cpu", kIconCpu, cpu_text, row.accent, row.foreground));

    row.right.push_back(
        plain("memory", kIconMemory, memory_label(facts.memory), row.accent, row.foreground));

    row.right.push_back(plain("filesystem", kIconDisk, disk_label(facts.disk), row.accent, row.foreground));

    const bool network_urgent = network_label_urgent(facts.network);
    row.right.push_back(plain("network", kIconNetwork, network_label(facts.network),
                              network_urgent ? row.urgent : row.accent,
                              network_urgent ? row.urgent : row.foreground));

    const bool volume_urgent = volume_label_urgent(facts.volume);
    row.right.push_back(plain("volume", kIconVolume, volume_label(facts.volume),
                              volume_urgent ? row.urgent : row.accent,
                              volume_urgent ? row.urgent : row.foreground));

    const bool battery_urgent = battery_label_urgent(facts.battery);
    row.right.push_back(plain("battery", kIconBattery, battery_label(facts.battery), row.accent,
                              battery_urgent ? row.urgent : row.foreground));

    // Bar text only. The forecast client lives in the dock. A weather push
    // does not enter the plugin while this card is closed.
    row.right.push_back(
        plain("weather", nullptr, weather_label(facts.weather_available, facts.weather_text), "",
              row.foreground));

    // Fixed word. A zones push is not this label, and it does not tick.
    row.right.push_back(plain("world-clock", nullptr, kWorldLabel, "", row.foreground));

    row.right.push_back(plain("date", kIconDate, date_label(facts.time), row.accent, row.foreground));
    return row;
}
