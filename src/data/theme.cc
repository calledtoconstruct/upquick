#include "data/theme.h"

#include "data/json.h"

#include <string>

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

namespace {

bool hex_color(const std::string &text)
{
    if (text.size() != 7 || text[0] != '#')
        return false;
    for (std::size_t i = 1; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!hex)
            return false;
    }
    return true;
}

bool font_family_ok(const std::string &text)
{
    if (text.empty() || text.size() > 128)
        return false;
    for (const unsigned char c : text) {
        if (c < 0x20 || c > 0x7e)
            return false;
        if (c == '/' || c == '\\' || c == '"' || c == '\'')
            return false;
    }
    return true;
}

void take_color(const JsonValue &root, const char *key, std::string *field)
{
    if (field == nullptr)
        return;
    const JsonValue *value = root.find(key);
    if (value == nullptr || value->type != JsonValue::Type::String || !hex_color(value->text))
        return;
    *field = value->text;
}

void take_font(const JsonValue &root, const char *key, std::string *field)
{
    if (field == nullptr)
        return;
    const JsonValue *value = root.find(key);
    if (value == nullptr || value->type != JsonValue::Type::String || !font_family_ok(value->text))
        return;
    *field = value->text;
}

} // namespace

ThemeSnapshot theme_from_text(const std::string &text, bool *invalid)
{
    ThemeSnapshot theme = default_theme(0);
    JsonValue root;
    if (!json_parse(text, &root) || root.type != JsonValue::Type::Object) {
        if (invalid != nullptr)
            *invalid = true;
        return theme;
    }
    if (invalid != nullptr)
        *invalid = false;
    take_color(root, "background", &theme.background);
    take_color(root, "foreground", &theme.foreground);
    take_color(root, "accent", &theme.accent);
    take_color(root, "urgent", &theme.urgent);
    take_font(root, "fontFamily", &theme.font_family);
    take_font(root, "iconFontFamily", &theme.icon_font_family);
    if (const JsonValue *size = root.find("fontSize")) {
        if (size->type == JsonValue::Type::Number && size->number == 13.0)
            theme.font_size = 13;
    }
    theme.available = true;
    return theme;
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
