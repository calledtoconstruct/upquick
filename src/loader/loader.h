#pragma once

#include "data/theme.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Process RSS bounds for one read. Not the 4 MiB engine heap.
inline constexpr std::size_t kEntryCap = 65536;
inline constexpr std::size_t kManifestCap = 4096;
inline constexpr std::size_t kConfigCap = 16384;
inline constexpr std::size_t kPngCap = 65536;
inline constexpr int kPngMaxEdge = 256;
inline constexpr int kAssetMax = 8;

// Roots the shell is allowed to pass in. Forbidden trees are never walked,
// even when a caller points a root at them.
struct LoaderEnv {
    std::string first_party_root;
    std::string user_root;
    std::string config_path;
    std::string home;
    std::string xdg_state_home;
    std::string xdg_data_home;
    std::string up_state_dir;
};

struct ZoneName {
    std::string label;
    std::string tz;
};

// Parsed config. Strings are stored, not executed.
struct ShellConfig {
    std::vector<std::string> enabled;
    std::vector<std::string> disabled;
    bool missing = false;
    bool invalid = false;
    bool rejected = false;
    std::string weather_place;
    bool latitude_set = false;
    double latitude = 0;
    bool longitude_set = false;
    double longitude = 0;
    bool zones_set = false;
    std::vector<ZoneName> zones;
    std::vector<std::pair<std::string, std::vector<std::string>>> actions;
};

struct PluginAsset {
    std::string name;
    std::string bytes;
};

struct PluginProgram {
    std::string id;
    std::string slot;
    std::string entry;
    std::string source;
    std::vector<PluginAsset> assets;
    bool user = false;
};

struct LoadResult {
    ShellConfig config;
    std::vector<PluginProgram> plugins;
};

struct ReadFile {
    bool ok = false;
    bool oversize = false;
    bool symlink = false;
    bool not_regular = false;
    std::string bytes;
};

// IANA-shaped name. A digit with no slash is a POSIX TZ rule and is rejected.
bool tz_name_ok(const std::string &tz);

std::vector<std::string> loader_forbidden_roots(const LoaderEnv &env);
bool loader_path_forbidden(const LoaderEnv &env, const std::string &path);

// openat + O_NOFOLLOW from dirfd. Oversize is rejected before a buffer is allocated.
// The fd is the only read; the path is not opened again.
ReadFile read_nofollow_at(int dirfd, const std::string &name, std::size_t cap);

// Walk every absolute component with openat and O_NOFOLLOW, including the last.
ReadFile read_nofollow_file(const std::string &absolute, std::size_t cap);

// True when both IHDR edges are in 1..256. Size is the caller's check.
bool png_ihdr_ok(const std::string &bytes);

LoadResult load_plugins(const LoaderEnv &env);

// Missing keeps the built-in theme. Oversize, a symlink, or a forbidden path
// is Rejected and does not apply a prefix. Invalid JSON does not apply a prefix.
ThemeFile read_theme_file(const LoaderEnv &env, const std::string &path);
