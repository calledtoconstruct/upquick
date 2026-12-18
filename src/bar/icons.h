#pragma once

// Polybar prefixes from config.ini. Private-use glyphs, drawn with the icon font.
inline constexpr const char *kIconMenu = " \uF01B ";
inline constexpr const char *kIconCpu = "\U000F04C5  ";
inline constexpr const char *kIconMemory = "\uF2DB  ";
inline constexpr const char *kIconDisk = "\uF1C0 ";
inline constexpr const char *kIconNetwork = "\uF1EB ";
inline constexpr const char *kIconMonitor = "\uF108 ";
inline constexpr const char *kIconBluetooth = "\uF293 ";
inline constexpr const char *kIconVolume = "\uF028 ";
inline constexpr const char *kIconBattery = "\uF240 ";
inline constexpr const char *kIconDate = "\uF133 ";

// Weather paints this when the snapshot is not available. Not a fetch.
inline constexpr const char *kLabelUnavailable = "\u2014";

// Fixed world-clock label. It does not tick and it is not a zone conversion.
inline constexpr const char *kWorldLabel = "World";

inline constexpr const char *kSeparator = "|";
