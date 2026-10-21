#pragma once

#include <cstdint>
#include <string>

inline constexpr const char *kThemeBackground = "#1e1e2e";
inline constexpr const char *kThemeForeground = "#cdd6f4";
inline constexpr const char *kThemeAccent = "#89b4fa";
inline constexpr const char *kThemeUrgent = "#f38ba8";
inline constexpr const char *kThemeFont = "DejaVu Sans Mono";
inline constexpr const char *kThemeIconFont = "Symbols Nerd Font";
inline constexpr int kThemeFontPx = 13;

struct ThemeSnapshot {
    std::uint64_t seq = 0;
    bool available = false;
    std::string reason;
    std::string background;
    std::string foreground;
    std::string accent;
    std::string urgent;
    std::string font_family;
    std::string icon_font_family;
    int font_size = kThemeFontPx;
};

ThemeSnapshot default_theme(std::uint64_t seq);
std::string theme_json(const ThemeSnapshot &snapshot);
