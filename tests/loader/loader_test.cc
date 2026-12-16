#include "data/actions.h"
#include "loader/loader.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

int g_failures = 0;

void fail(int line, const char *text)
{
    std::fprintf(stderr, "fail loader_test.cc:%d: %s\n", line, text);
    ++g_failures;
}

void expect(bool condition, const char *text, int line)
{
    if (!condition)
        fail(line, text);
}

void expect_int(int actual, int wanted, const char *text, int line)
{
    if (actual == wanted)
        return;
    std::fprintf(stderr, "fail loader_test.cc:%d: %s actual=%d wanted=%d\n", line, text, actual, wanted);
    ++g_failures;
}

void remove_tree(const std::string &path)
{
    struct stat st;
    if (::lstat(path.c_str(), &st) != 0)
        return;
    if (!S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode)) {
        ::unlink(path.c_str());
        return;
    }
    DIR *dir = ::opendir(path.c_str());
    if (dir != nullptr) {
        while (const dirent *entry = ::readdir(dir)) {
            if (std::strcmp(entry->d_name, ".") == 0 || std::strcmp(entry->d_name, "..") == 0)
                continue;
            remove_tree(path + "/" + entry->d_name);
        }
        ::closedir(dir);
    }
    ::rmdir(path.c_str());
}

bool make_dir(const std::string &path)
{
    if (::mkdir(path.c_str(), 0700) == 0 || errno == EEXIST)
        return true;
    return false;
}

bool write_bytes(const std::string &path, const std::string &bytes)
{
    std::ofstream out(path, std::ios::binary);
    if (!out)
        return false;
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(out);
}

std::string pad(std::string text, std::size_t size)
{
    if (text.size() > size)
        return {};
    text.append(size - text.size(), ' ');
    return text;
}

std::string png_ihdr(unsigned width, unsigned height)
{
    std::string bytes(24, '\0');
    const unsigned char sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    for (int i = 0; i < 8; ++i)
        bytes[static_cast<std::size_t>(i)] = static_cast<char>(sig[i]);
    bytes[11] = 13;
    bytes[12] = 'I';
    bytes[13] = 'H';
    bytes[14] = 'D';
    bytes[15] = 'R';
    bytes[16] = static_cast<char>((width >> 24) & 0xff);
    bytes[17] = static_cast<char>((width >> 16) & 0xff);
    bytes[18] = static_cast<char>((width >> 8) & 0xff);
    bytes[19] = static_cast<char>(width & 0xff);
    bytes[20] = static_cast<char>((height >> 24) & 0xff);
    bytes[21] = static_cast<char>((height >> 16) & 0xff);
    bytes[22] = static_cast<char>((height >> 8) & 0xff);
    bytes[23] = static_cast<char>(height & 0xff);
    return bytes;
}

struct Temp {
    std::string path;

    Temp()
    {
        char buf[] = "/tmp/upquick-loader-XXXXXX";
        if (::mkdtemp(buf) != nullptr)
            path = buf;
    }

    ~Temp()
    {
        if (!path.empty())
            remove_tree(path);
    }
};

LoaderEnv env_at(const std::string &root)
{
    LoaderEnv env;
    env.home = root + "/home";
    env.first_party_root = root + "/share/plugins";
    env.user_root = env.home + "/.config/upquick/plugins";
    env.config_path = env.home + "/.config/upquick/config.json";
    env.xdg_state_home = env.home + "/.local/state";
    env.xdg_data_home = env.home + "/.local/share";
    env.up_state_dir = root + "/up-state";
    return env;
}

bool prepare_env(const LoaderEnv &env)
{
    const std::size_t slash = env.first_party_root.rfind('/');
    const bool share = slash != std::string::npos && make_dir(env.first_party_root.substr(0, slash));
    return share && make_dir(env.home) && make_dir(env.home + "/.config")
        && make_dir(env.home + "/.config/upquick") && make_dir(env.user_root)
        && make_dir(env.first_party_root) && make_dir(env.home + "/.local")
        && make_dir(env.xdg_state_home) && make_dir(env.xdg_data_home) && make_dir(env.up_state_dir);
}

bool write_plugin(const std::string &root, const std::string &id, const std::string &slot,
                  const std::string &source, const std::string &manifest_extra = {})
{
    const std::string dir = root + "/" + id;
    if (!make_dir(dir))
        return false;
    std::string manifest = std::string("{\"id\":\"") + id + "\",\"slot\":\"" + slot + "\"";
    if (!manifest_extra.empty())
        manifest += "," + manifest_extra;
    manifest += "}";
    if (!write_bytes(dir + "/upquick.json", manifest))
        return false;
    return write_bytes(dir + "/main.js", source);
}

const PluginProgram *find_id(const LoadResult &result, const std::string &id)
{
    for (const PluginProgram &program : result.plugins) {
        if (program.id == id)
            return &program;
    }
    return nullptr;
}

void check_forbidden()
{
    Temp temp;
    expect(!temp.path.empty(), "temp dir", __LINE__);
    if (temp.path.empty())
        return;
    const LoaderEnv env = env_at(temp.path);
    expect(loader_path_forbidden(env, "/usr/local/share/up"), "up root is forbidden", __LINE__);
    expect(loader_path_forbidden(env, "/usr/local/share/up/plugins"), "up plugins are forbidden", __LINE__);
    expect(!loader_path_forbidden(env, "/usr/local/share/upquick"), "upquick is not under up", __LINE__);
    expect(!loader_path_forbidden(env, "/usr/local/share/upquick/plugins"), "upquick plugins are allowed",
           __LINE__);
    expect(loader_path_forbidden(env, "/var/lib/up/plugins"), "var lib up is forbidden", __LINE__);
    expect(loader_path_forbidden(env, "/var/lib//up/plugins"), "double-slash var lib up is forbidden", __LINE__);
    expect(loader_path_forbidden(env, "/usr/local/share//up"), "double-slash up root is forbidden", __LINE__);
    expect(loader_path_forbidden(env, "/usr/local/share//up/plugins"), "double-slash up plugins are forbidden",
           __LINE__);
    expect(!loader_path_forbidden(env, "/usr/local/share//upquick"), "double-slash upquick is not under up",
           __LINE__);
    expect(loader_path_forbidden(env, env.xdg_state_home + "/up/plugins"), "state up plugins are forbidden",
           __LINE__);
    LoaderEnv slashed_state = env;
    slashed_state.xdg_state_home = env.xdg_state_home + "/";
    expect(loader_path_forbidden(slashed_state, env.xdg_state_home + "/up/plugins"),
           "trailing state home still forbids canonical plugins", __LINE__);
    expect(loader_path_forbidden(env, env.home + "/.config/up-bundles"), "up-bundles config is forbidden",
           __LINE__);
    expect(loader_path_forbidden(env, env.xdg_data_home + "/up-bundles"), "up-bundles data is forbidden",
           __LINE__);
    expect(loader_path_forbidden(env, env.up_state_dir + "/plugins"), "UP_STATE_DIR plugins are forbidden",
           __LINE__);

    expect(prepare_env(env), "prepare forbidden roots", __LINE__);
    const std::string state_plugins = env.xdg_state_home + "/up/plugins";
    expect(make_dir(env.xdg_state_home + "/up") && make_dir(state_plugins), "state plugin dir", __LINE__);
    expect(write_plugin(state_plugins, "calendar", "date", "var fromState = 1;\n"), "state plugin", __LINE__);
    LoaderEnv pointed = env;
    pointed.user_root = state_plugins;
    pointed.first_party_root = state_plugins;
    const LoadResult hidden = load_plugins(pointed);
    expect(hidden.plugins.empty(), "forbidden root loads nothing", __LINE__);

    LoaderEnv slashed_load = slashed_state;
    slashed_load.user_root = state_plugins;
    slashed_load.first_party_root = state_plugins;
    const LoadResult slashed_hidden = load_plugins(slashed_load);
    expect(slashed_hidden.plugins.empty(), "trailing state home loads nothing", __LINE__);
}

void check_symlink_and_nofollow()
{
    Temp temp;
    expect(!temp.path.empty(), "temp dir", __LINE__);
    if (temp.path.empty())
        return;
    const LoaderEnv env = env_at(temp.path);
    expect(prepare_env(env), "prepare symlink roots", __LINE__);
    expect(write_plugin(env.first_party_root, "calendar", "date", "var ok = 1;\n"), "real calendar", __LINE__);

    const std::string linked_root = temp.path + "/linked-root";
    expect(::symlink(env.first_party_root.c_str(), linked_root.c_str()) == 0, "root symlink", __LINE__);
    LoaderEnv rooted = env;
    rooted.first_party_root = linked_root;
    const LoadResult via_root = load_plugins(rooted);
    expect(find_id(via_root, "calendar") == nullptr, "symlink root is rejected", __LINE__);

    const std::string alias = env.first_party_root + "/alias";
    expect(::symlink("calendar", alias.c_str()) == 0, "dir symlink", __LINE__);
    const LoadResult with_alias = load_plugins(env);
    expect(find_id(with_alias, "calendar") != nullptr, "real dir still loads", __LINE__);
    expect_int(static_cast<int>(with_alias.plugins.size()), 1, "symlink dir is not a second plugin", __LINE__);

    const std::string entry_link = env.first_party_root + "/calendar/main.js";
    expect(::unlink(entry_link.c_str()) == 0, "replace entry", __LINE__);
    expect(write_bytes(env.first_party_root + "/calendar/real.js", "var ok = 1;\n"), "real entry", __LINE__);
    expect(::symlink("real.js", entry_link.c_str()) == 0, "entry symlink", __LINE__);
    const LoadResult linked_entry = load_plugins(env);
    expect(find_id(linked_entry, "calendar") == nullptr, "symlink entry is rejected", __LINE__);

    const std::string note_dir = temp.path + "/notes";
    expect(make_dir(note_dir), "note dir", __LINE__);
    expect(write_bytes(note_dir + "/note.txt", "secret-bytes"), "note", __LINE__);
    const std::string note_link = temp.path + "/note-link";
    expect(::symlink(note_dir.c_str(), note_link.c_str()) == 0, "middle symlink", __LINE__);
    const ReadFile through = read_nofollow_file(note_link + "/note.txt", 64);
    expect(!through.ok && through.symlink && through.bytes.empty(), "O_NOFOLLOW rejects the link", __LINE__);
    expect(through.bytes.find("secret") == std::string::npos, "link target bytes stay out", __LINE__);

    const std::string final_link = note_dir + "/linked.txt";
    expect(::symlink("note.txt", final_link.c_str()) == 0, "final symlink", __LINE__);
    const ReadFile final_file = read_nofollow_file(final_link, 64);
    expect(!final_file.ok && final_file.symlink && final_file.bytes.empty(), "final symlink is rejected",
           __LINE__);
}

void check_oversize()
{
    Temp temp;
    expect(!temp.path.empty(), "temp dir", __LINE__);
    if (temp.path.empty())
        return;
    const LoaderEnv env = env_at(temp.path);
    expect(prepare_env(env), "prepare oversize", __LINE__);
    expect(write_plugin(env.first_party_root, "calendar", "date", "var ok = 1;\n"), "calendar", __LINE__);
    expect(write_plugin(env.first_party_root, "volume", "volume", "var vol = 1;\n"), "volume", __LINE__);

    std::string huge(kEntryCap + 1, 'x');
    huge.replace(0, 6, "SECRET");
    expect(write_bytes(env.first_party_root + "/calendar/main.js", huge), "oversize entry", __LINE__);
    const ReadFile entry = read_nofollow_file(env.first_party_root + "/calendar/main.js", kEntryCap);
    expect(!entry.ok && entry.oversize && entry.bytes.empty(), "oversize entry is not read", __LINE__);
    const LoadResult over_entry = load_plugins(env);
    expect(find_id(over_entry, "calendar") == nullptr, "oversize entry does not load", __LINE__);
    expect(find_id(over_entry, "volume") != nullptr, "sibling survives oversize entry", __LINE__);

    const std::string exact_entry(kEntryCap, 'a');
    expect(write_bytes(env.first_party_root + "/calendar/main.js", exact_entry), "exact entry", __LINE__);
    const LoadResult exact = load_plugins(env);
    const PluginProgram *calendar = find_id(exact, "calendar");
    expect(calendar != nullptr && calendar->source.size() == kEntryCap, "exact entry cap may load", __LINE__);

    const std::string manifest = pad("{\"id\":\"calendar\",\"slot\":\"date\"}", kManifestCap);
    expect(manifest.size() == kManifestCap, "manifest pad", __LINE__);
    expect(write_bytes(env.first_party_root + "/calendar/upquick.json", manifest), "exact manifest", __LINE__);
    const LoadResult exact_manifest = load_plugins(env);
    expect(find_id(exact_manifest, "calendar") != nullptr, "exact manifest cap may load", __LINE__);

    std::string big_manifest = "{\"id\":\"calendar\",\"slot\":\"date\"}";
    big_manifest.append(kManifestCap + 1 - big_manifest.size(), ' ');
    expect(write_bytes(env.first_party_root + "/calendar/upquick.json", big_manifest), "oversize manifest",
           __LINE__);
    const ReadFile manifest_file =
        read_nofollow_file(env.first_party_root + "/calendar/upquick.json", kManifestCap);
    expect(!manifest_file.ok && manifest_file.oversize && manifest_file.bytes.empty(),
           "oversize manifest is not read", __LINE__);
    const LoadResult over_manifest = load_plugins(env);
    expect(find_id(over_manifest, "calendar") == nullptr, "oversize manifest does not load", __LINE__);
    expect(find_id(over_manifest, "volume") != nullptr, "sibling survives oversize manifest", __LINE__);

    expect(write_bytes(env.first_party_root + "/calendar/upquick.json",
                       "{\"id\":\"calendar\",\"slot\":\"date\",\"assets\":[\"icon.png\"]}"),
           "png manifest", __LINE__);
    expect(write_bytes(env.first_party_root + "/calendar/main.js", "var ok = 1;\n"), "png entry", __LINE__);
    std::string big_png(kPngCap + 1, '\0');
    const std::string header = png_ihdr(1, 1);
    big_png.replace(0, header.size(), header);
    expect(write_bytes(env.first_party_root + "/calendar/icon.png", big_png), "oversize png", __LINE__);
    const ReadFile png = read_nofollow_file(env.first_party_root + "/calendar/icon.png", kPngCap);
    expect(!png.ok && png.oversize && png.bytes.empty(), "oversize png is not read", __LINE__);
    const LoadResult over_png = load_plugins(env);
    expect(find_id(over_png, "calendar") == nullptr, "oversize png does not load", __LINE__);

    std::string exact_png(kPngCap, '\0');
    exact_png.replace(0, header.size(), header);
    expect(write_bytes(env.first_party_root + "/calendar/icon.png", exact_png), "exact png", __LINE__);
    const LoadResult png_ok = load_plugins(env);
    const PluginProgram *with_png = find_id(png_ok, "calendar");
    expect(with_png != nullptr && with_png->assets.size() == 1 && with_png->assets[0].bytes.size() == kPngCap,
           "exact png cap may load", __LINE__);

    expect(write_bytes(env.first_party_root + "/calendar/icon.png", png_ihdr(0, 8)), "zero edge", __LINE__);
    expect(!png_ihdr_ok(png_ihdr(0, 8)), "IHDR width 0", __LINE__);
    expect(find_id(load_plugins(env), "calendar") == nullptr, "zero edge does not load", __LINE__);
    expect(write_bytes(env.first_party_root + "/calendar/icon.png", png_ihdr(257, 1)), "wide edge", __LINE__);
    expect(!png_ihdr_ok(png_ihdr(257, 1)), "IHDR width 257", __LINE__);
    expect(find_id(load_plugins(env), "calendar") == nullptr, "edge 257 does not load", __LINE__);
    expect(png_ihdr_ok(png_ihdr(1, 256)), "edge 256 is allowed", __LINE__);
}

void check_config_and_slots()
{
    Temp temp;
    expect(!temp.path.empty(), "temp dir", __LINE__);
    if (temp.path.empty())
        return;
    const LoaderEnv env = env_at(temp.path);
    expect(prepare_env(env), "prepare config", __LINE__);
    expect(write_plugin(env.first_party_root, "calendar", "date", "var cal = 1;\n"), "calendar", __LINE__);
    expect(write_plugin(env.first_party_root, "volume", "volume", "var vol = 1;\n"), "volume", __LINE__);
    expect(write_plugin(env.user_root, "user-cal", "date", "var user = 1;\n"), "user calendar", __LINE__);
    expect(write_plugin(env.first_party_root, "nope", "memory", "var no = 1;\n", "\"entry\":\"main.js\""),
           "bad slot dir", __LINE__);
    expect(write_bytes(env.first_party_root + "/nope/upquick.json", "{\"id\":\"nope\",\"slot\":\"memory\"}"),
           "bad slot manifest", __LINE__);

    const LoadResult defaults = load_plugins(env);
    expect(defaults.config.missing, "missing config uses defaults", __LINE__);
    expect(find_id(defaults, "calendar") != nullptr, "calendar defaults on", __LINE__);
    expect(find_id(defaults, "volume") != nullptr, "volume defaults on", __LINE__);
    expect(find_id(defaults, "user-cal") == nullptr, "user id loads only when enabled", __LINE__);
    expect(find_id(defaults, "nope") == nullptr, "bad slot is rejected", __LINE__);

    expect(write_bytes(env.config_path, "{\"disabled\":[\"calendar\"]}"), "disable calendar", __LINE__);
    const LoadResult disabled = load_plugins(env);
    expect(find_id(disabled, "calendar") == nullptr, "disabled id does not load", __LINE__);
    expect(find_id(disabled, "volume") != nullptr, "other first-party stays", __LINE__);

    expect(write_bytes(env.config_path, "{\"enabled\":[\"calendar\"],\"disabled\":[\"calendar\"]}"),
           "both lists", __LINE__);
    expect(find_id(load_plugins(env), "calendar") == nullptr, "id in both lists does not load", __LINE__);

    expect(write_bytes(env.config_path, "{\"enabled\":[\"user-cal\"]}"), "enable user", __LINE__);
    const LoadResult won = load_plugins(env);
    expect(find_id(won, "user-cal") != nullptr, "enabled user loads", __LINE__);
    expect(find_id(won, "calendar") == nullptr, "user slot wins over first-party", __LINE__);
    expect_int(static_cast<int>(won.plugins.size()), 2, "volume remains beside the user slot", __LINE__);

    expect(write_plugin(env.user_root, "aaa-cal", "date", "var a = 1;\n"), "aaa", __LINE__);
    expect(write_plugin(env.user_root, "bbb-cal", "date", "var b = 1;\n"), "bbb", __LINE__);
    expect(write_bytes(env.config_path, "{\"enabled\":[\"bbb-cal\",\"aaa-cal\"]}"), "two users", __LINE__);
    const LoadResult tie = load_plugins(env);
    expect(find_id(tie, "aaa-cal") != nullptr, "lowest user id wins the slot", __LINE__);
    expect(find_id(tie, "bbb-cal") == nullptr, "higher user id loses the slot", __LINE__);

    const std::string exact_config = pad("{\"enabled\":[\"user-cal\"]}", kConfigCap);
    expect(exact_config.size() == kConfigCap, "config pad", __LINE__);
    expect(write_bytes(env.config_path, exact_config), "exact config", __LINE__);
    const LoadResult exact = load_plugins(env);
    expect(!exact.config.invalid && !exact.config.rejected, "exact config is valid", __LINE__);
    expect(find_id(exact, "user-cal") != nullptr, "exact config cap may enable a user", __LINE__);

    std::string over_config(kConfigCap + 1, ' ');
    over_config.replace(0, 24, "{\"enabled\":[\"user-cal\"]}");
    expect(write_bytes(env.config_path, over_config), "oversize config", __LINE__);
    const ReadFile config_file = read_nofollow_file(env.config_path, kConfigCap);
    expect(!config_file.ok && config_file.oversize && config_file.bytes.empty(), "oversize config is not read",
           __LINE__);
    const LoadResult over = load_plugins(env);
    expect(over.config.rejected && !over.config.invalid, "oversize config is rejected, not invalid JSON",
           __LINE__);
    expect(find_id(over, "user-cal") == nullptr, "oversize config does not enable a user", __LINE__);
    expect(find_id(over, "calendar") != nullptr, "first-party still loads", __LINE__);

    expect(write_bytes(env.config_path, "{"), "invalid json", __LINE__);
    const LoadResult invalid = load_plugins(env);
    expect(invalid.config.invalid && !invalid.config.rejected, "invalid JSON is flagged", __LINE__);
    expect(find_id(invalid, "user-cal") == nullptr, "invalid JSON does not enable a user", __LINE__);
    expect(find_id(invalid, "calendar") != nullptr, "invalid JSON keeps first-party defaults", __LINE__);

    expect(write_bytes(env.first_party_root + "/volume/upquick.json",
                       "{\"id\":\"volume\",\"slot\":\"volume\",\"entry\":\"plugin.manifest\"}"),
           "forbidden entry", __LINE__);
    expect(write_bytes(env.first_party_root + "/volume/plugin.manifest", "nope"), "old manifest name", __LINE__);
    expect(find_id(load_plugins(env), "volume") == nullptr, "plugin.manifest is not an entry", __LINE__);
}

void check_theme()
{
    Temp temp;
    expect(!temp.path.empty(), "theme temp", __LINE__);
    if (temp.path.empty())
        return;
    const LoaderEnv env = env_at(temp.path);
    expect(prepare_env(env), "prepare theme", __LINE__);
    const std::string path = env.home + "/.config/upquick/theme.json";

    const ThemeFile missing = read_theme_file(env, path);
    expect(missing.read == ThemeRead::Missing, "missing theme file", __LINE__);
    expect(missing.snapshot.background == "#1e1e2e", "missing theme keeps the default", __LINE__);
    expect(missing.snapshot.font_size == 13, "missing theme font size", __LINE__);

    const char *applied =
        "{\"background\":\"#1C1812\",\"foreground\":\"nope\",\"accent\":\"#D97706\","
        "\"urgent\":\"#C2410C\",\"fontFamily\":\"JetBrains Mono\","
        "\"iconFontFamily\":\"Symbols Nerd Font\",\"fontSize\":13,"
        "\"weather\":{\"latitude\":1}}";
    expect(write_bytes(path, applied), "theme file", __LINE__);
    const ThemeFile theme = read_theme_file(env, path);
    expect(theme.read == ThemeRead::Applied, "theme file applies", __LINE__);
    expect(theme.snapshot.background == "#1C1812", "theme background", __LINE__);
    expect(theme.snapshot.foreground == "#cdd6f4", "bad foreground keeps the default", __LINE__);
    expect(theme.snapshot.accent == "#D97706", "theme accent", __LINE__);
    expect(theme.snapshot.urgent == "#C2410C", "theme urgent", __LINE__);
    expect(theme.snapshot.font_family == "JetBrains Mono", "theme font", __LINE__);
    expect(theme.snapshot.icon_font_family == "Symbols Nerd Font", "theme icon font", __LINE__);
    expect(theme.snapshot.font_size == 13, "theme font size 13", __LINE__);
    expect(theme.snapshot.seq == 1, "theme seq", __LINE__);

    expect(write_bytes(path, "{\"fontFamily\":\"/tmp/evil\",\"fontSize\":20,\"background\":\"#abc\"}"),
           "bad theme fields", __LINE__);
    const ThemeFile bad = read_theme_file(env, path);
    expect(bad.read == ThemeRead::Applied, "bad fields still apply the object", __LINE__);
    expect(bad.snapshot.font_family == "DejaVu Sans Mono", "path font is rejected", __LINE__);
    expect(bad.snapshot.font_size == 13, "font size other than 13 stays 13", __LINE__);
    expect(bad.snapshot.background == "#1e1e2e", "short color stays default", __LINE__);

    expect(write_bytes(path, "{"), "invalid theme", __LINE__);
    const ThemeFile invalid = read_theme_file(env, path);
    expect(invalid.read == ThemeRead::Invalid, "invalid theme json", __LINE__);
    expect(invalid.snapshot.background == "#1e1e2e", "invalid theme keeps defaults", __LINE__);

    std::string exact = std::string("{\"background\":\"#112233\"}");
    expect(exact.size() <= kThemeCap, "theme pad room", __LINE__);
    exact.append(kThemeCap - exact.size(), ' ');
    expect(write_bytes(path, exact), "exact theme cap", __LINE__);
    const ThemeFile capped = read_theme_file(env, path);
    expect(capped.read == ThemeRead::Applied, "exact theme cap applies", __LINE__);
    expect(capped.snapshot.background == "#112233", "exact theme color", __LINE__);

    std::string over(kThemeCap + 1, ' ');
    over.replace(0, 24, "{\"background\":\"#abcdef\"}");
    expect(write_bytes(path, over), "oversize theme", __LINE__);
    const ReadFile raw = read_nofollow_file(path, kThemeCap);
    expect(!raw.ok && raw.oversize && raw.bytes.empty(), "oversize theme is not read", __LINE__);
    const ThemeFile rejected = read_theme_file(env, path);
    expect(rejected.read == ThemeRead::Rejected, "oversize theme is rejected", __LINE__);
    expect(rejected.snapshot.background == "#1e1e2e", "oversize theme does not apply a prefix", __LINE__);

    expect(::unlink(path.c_str()) == 0, "remove theme file", __LINE__);
    expect(::symlink("/etc/passwd", path.c_str()) == 0, "theme symlink", __LINE__);
    const ThemeFile link = read_theme_file(env, path);
    expect(link.read == ThemeRead::Rejected, "theme symlink is rejected", __LINE__);
    expect(link.snapshot.background == "#1e1e2e", "theme symlink keeps defaults", __LINE__);

    const ThemeFile forbidden = read_theme_file(env, env.up_state_dir + "/plugins/theme.json");
    expect(forbidden.read == ThemeRead::Rejected, "theme path in up state is rejected", __LINE__);
    expect(forbidden.snapshot.background == "#1e1e2e", "forbidden theme keeps defaults", __LINE__);
}

} // namespace

int main()
{
    check_forbidden();
    check_symlink_and_nofollow();
    check_oversize();
    check_config_and_slots();
    check_theme();
    if (g_failures != 0) {
        std::fprintf(stderr, "upquick: loader_test %d failed\n", g_failures);
        return 1;
    }
    std::printf("upquick: loader_test ok\n");
    return 0;
}
