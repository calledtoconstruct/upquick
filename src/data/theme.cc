#include "data/theme.h"

#include "data/json.h"

ThemeSnapshot default_theme(std::uint64_t seq)
{
    ThemeSnapshot snapshot;
    snapshot.seq = seq;
    snapshot.available = true;
    snapshot.background = kThemeBackground;
    snapshot.foreground = kThemeForeground;
    snapshot.accent = kThemeAccent;
    snapshot.urgent = kThemeUrgent;
    snapshot.font_family = kThemeFont;
    snapshot.icon_font_family = kThemeIconFont;
    snapshot.font_size = kThemeFontPx;
    return snapshot;
}

std::string theme_json(const ThemeSnapshot &snapshot)
{
    if (!snapshot.available)
        return json_unavailable("theme", snapshot.seq, snapshot.reason.c_str());
    JsonWriter writer;
    writer.begin_object();
    writer.key("source");
    writer.string("theme");
    writer.key("seq");
    writer.integer(static_cast<long long>(snapshot.seq));
    writer.key("available");
    writer.boolean(true);
    writer.key("background");
    writer.string(snapshot.background);
    writer.key("foreground");
    writer.string(snapshot.foreground);
    writer.key("accent");
    writer.string(snapshot.accent);
    writer.key("urgent");
    writer.string(snapshot.urgent);
    writer.key("fontFamily");
    writer.string(snapshot.font_family);
    writer.key("iconFontFamily");
    writer.string(snapshot.icon_font_family);
    writer.key("fontSize");
    writer.integer(snapshot.font_size);
    writer.end_object();
    return writer.str();
}
