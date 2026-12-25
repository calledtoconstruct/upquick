#include "loader/loader.h"

#include "data/actions.h"
#include "data/json.h"

#include <cerrno>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

struct Fd {
    int fd = -1;

    explicit Fd(int value = -1)
        : fd(value)
    {
    }

    ~Fd()
    {
        if (fd >= 0)
            ::close(fd);
    }

    Fd(const Fd &) = delete;
    Fd &operator=(const Fd &) = delete;

    Fd(Fd &&other) noexcept
        : fd(other.fd)
    {
        other.fd = -1;
    }

    Fd &operator=(Fd &&other) noexcept
    {
        if (this != &other) {
            if (fd >= 0)
                ::close(fd);
            fd = other.fd;
            other.fd = -1;
        }
        return *this;
    }

    int get() const
    {
        return fd;
    }

    int release()
    {
        const int value = fd;
        fd = -1;
        return value;
    }
};

std::string trim_slash(std::string path)
{
    while (path.size() > 1 && path.back() == '/')
        path.pop_back();
    return path;
}

// Empty components only. "." and ".." are kept; this is not realpath.
std::string collapse_empty(const std::string &path)
{
    if (path.empty())
        return {};
    const bool absolute = path.front() == '/';
    std::string out = absolute ? std::string("/") : std::string();
    std::size_t index = absolute ? 1 : 0;
    bool any = false;
    while (index < path.size()) {
        const std::size_t slash = path.find('/', index);
        const std::string part = path.substr(index, slash == std::string::npos ? std::string::npos : slash - index);
        index = slash == std::string::npos ? path.size() : slash + 1;
        if (part.empty())
            continue;
        if (any)
            out.push_back('/');
        out += part;
        any = true;
    }
    return out;
}

bool path_under(const std::string &path, const std::string &root)
{
    const std::string file = collapse_empty(path);
    const std::string base = collapse_empty(root);
    if (file.empty() || base.empty())
        return false;
    if (file == base)
        return true;
    return file.size() > base.size() && file.compare(0, base.size(), base) == 0 && file[base.size()] == '/';
}

bool safe_component(const std::string &name)
{
    if (name.empty() || name == "." || name == ".." || name.size() > 255)
        return false;
    return name.find('/') == std::string::npos && name.find('\\') == std::string::npos;
}

bool id_ok(const std::string &id)
{
    if (id.empty() || id.size() > 64)
        return false;
    for (unsigned char c : id) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'))
            return false;
    }
    return true;
}

bool listed(const std::vector<std::string> &ids, const std::string &id)
{
    for (const std::string &entry : ids) {
        if (entry == id)
            return true;
    }
    return false;
}

bool default_first_party(const std::string &id)
{
    return id == "calendar" || id == "volume" || id == "weather" || id == "world-clock" || id == "battery"
        || id == "menu" || id == "power" || id == "lock" || id == "monitors" || id == "bluetooth"
        || id == "notifications" || id == "clipboard" || id == "ai-usage" || id == "bar-order" || id == "more";
}

bool slot_ok(const std::string &slot)
{
    return slot == "date" || slot == "volume" || slot == "weather" || slot == "world-clock"
        || slot == "battery" || slot == "menu" || slot == "power" || slot == "lock" || slot == "monitors"
        || slot == "bluetooth" || slot == "notifications" || slot == "clipboard" || slot == "ai-usage" || slot == "bar-order"
        || slot == "more";
}

bool forbidden_entry_name(const std::string &name)
{
    return name == "plugin.manifest" || name == "bundle.manifest";
}

bool relative_file(const std::string &name)
{
    return safe_component(name) && !forbidden_entry_name(name);
}

bool png_name(const std::string &name)
{
    if (!relative_file(name) || name.size() < 5)
        return false;
    return name.compare(name.size() - 4, 4, ".png") == 0;
}

bool tz_ok(const std::string &tz)
{
    if (tz.empty() || tz.size() > 128 || tz.front() == '/')
        return false;
    bool slash = false;
    bool digit = false;
    std::size_t begin = 0;
    for (std::size_t i = 0; i <= tz.size(); ++i) {
        if (i == tz.size() || tz[i] == '/') {
            if (i == begin)
                return false;
            if (i != tz.size())
                slash = true;
            begin = i + 1;
            continue;
        }
        const unsigned char c = static_cast<unsigned char>(tz[i]);
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'
            || c == '+' || c == '-';
        if (!ok)
            return false;
        if (c >= '0' && c <= '9')
            digit = true;
    }
    // EST5EDT matches the character pattern and is still a POSIX TZ rule.
    if (digit && !slash)
        return false;
    return true;
}

uint32_t read_be32(const unsigned char *bytes)
{
    return (static_cast<uint32_t>(bytes[0]) << 24) | (static_cast<uint32_t>(bytes[1]) << 16)
        | (static_cast<uint32_t>(bytes[2]) << 8) | static_cast<uint32_t>(bytes[3]);
}

int open_directory(int dirfd, const std::string &name)
{
    if (!safe_component(name))
        return -1;
    return ::openat(dirfd, name.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
}

Fd open_absolute_dir(const std::string &absolute)
{
    if (absolute.empty() || absolute.front() != '/')
        return Fd();
    Fd fd(::open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (fd.get() < 0)
        return Fd();
    std::size_t index = 1;
    while (index < absolute.size()) {
        const std::size_t slash = absolute.find('/', index);
        const std::string part = absolute.substr(index, slash == std::string::npos ? std::string::npos : slash - index);
        index = slash == std::string::npos ? absolute.size() : slash + 1;
        if (part.empty())
            continue;
        const int next = open_directory(fd.get(), part);
        if (next < 0) {
            const int saved = errno;
            fd = Fd();
            errno = saved;
            return Fd();
        }
        fd = Fd(next);
    }
    return fd;
}

std::string parent_path(const std::string &absolute)
{
    const std::string path = trim_slash(absolute);
    const std::size_t slash = path.rfind('/');
    if (slash == std::string::npos)
        return {};
    if (slash == 0)
        return "/";
    return path.substr(0, slash);
}

std::string final_component(const std::string &absolute)
{
    const std::string path = trim_slash(absolute);
    const std::size_t slash = path.rfind('/');
    if (slash == std::string::npos)
        return path;
    return path.substr(slash + 1);
}

const JsonValue *field(const JsonValue &object, const char *key)
{
    if (object.type != JsonValue::Type::Object)
        return nullptr;
    return object.find(key);
}

bool parse_id_array(const JsonValue &value, std::vector<std::string> *ids)
{
    if (value.type != JsonValue::Type::Array || ids == nullptr)
        return false;
    ids->clear();
    for (const JsonValue &entry : value.array) {
        if (entry.type != JsonValue::Type::String || !id_ok(entry.text))
            continue;
        if (!listed(*ids, entry.text))
            ids->push_back(entry.text);
    }
    return true;
}

void parse_actions(const JsonValue &value, ShellConfig *config)
{
    if (config == nullptr || value.type != JsonValue::Type::Object)
        return;
    for (const auto &entry : value.object) {
        if (volume_level_id(entry.first, nullptr))
            continue;
        if (!known_command(entry.first) || entry.second.type != JsonValue::Type::Array)
            continue;
        const std::vector<JsonValue> &items = entry.second.array;
        if (items.empty() || items.size() > 8)
            continue;
        std::vector<std::string> argv;
        bool ok = true;
        for (const JsonValue &item : items) {
            if (item.type != JsonValue::Type::String || item.text.size() > 256) {
                ok = false;
                break;
            }
            argv.push_back(item.text);
        }
        if (!ok || argv_uses_shell(argv))
            continue;
        config->actions.emplace_back(entry.first, std::move(argv));
    }
}

void parse_zones(const JsonValue &value, ShellConfig *config)
{
    if (config == nullptr || value.type != JsonValue::Type::Array)
        return;
    config->zones_set = true;
    for (const JsonValue &entry : value.array) {
        if (config->zones.size() >= 6)
            break;
        if (entry.type != JsonValue::Type::Object)
            continue;
        const JsonValue *label = entry.find("label");
        const JsonValue *tz = entry.find("tz");
        if (label == nullptr || tz == nullptr || label->type != JsonValue::Type::String
            || tz->type != JsonValue::Type::String)
            continue;
        if (!tz_ok(tz->text))
            continue;
        ZoneName zone;
        zone.label = label->text;
        zone.tz = tz->text;
        config->zones.push_back(std::move(zone));
    }
}

bool finite_number(const JsonValue &value, double *out)
{
    if (value.type != JsonValue::Type::Number || out == nullptr)
        return false;
    if (value.number != value.number)
        return false;
    *out = value.number;
    return true;
}

ShellConfig parse_config_text(const std::string &text, bool *invalid)
{
    ShellConfig config;
    JsonValue root;
    if (!json_parse(text, &root) || root.type != JsonValue::Type::Object) {
        if (invalid != nullptr)
            *invalid = true;
        config.invalid = true;
        return config;
    }
    if (const JsonValue *enabled = field(root, "enabled")) {
        if (!parse_id_array(*enabled, &config.enabled))
            config.enabled.clear();
    }
    if (const JsonValue *disabled = field(root, "disabled")) {
        if (!parse_id_array(*disabled, &config.disabled))
            config.disabled.clear();
    }
    if (const JsonValue *weather = field(root, "weather")) {
        if (weather->type == JsonValue::Type::Object) {
            if (const JsonValue *place = weather->find("place")) {
                if (place->type == JsonValue::Type::String)
                    config.weather_place = place->text;
            }
            if (const JsonValue *latitude = weather->find("latitude")) {
                if (latitude->type == JsonValue::Type::Null) {
                    config.latitude_set = false;
                } else if (!finite_number(*latitude, &config.latitude)) {
                    config.latitude_set = false;
                } else {
                    config.latitude_set = true;
                }
            }
            if (const JsonValue *longitude = weather->find("longitude")) {
                if (longitude->type == JsonValue::Type::Null) {
                    config.longitude_set = false;
                } else if (!finite_number(*longitude, &config.longitude)) {
                    config.longitude_set = false;
                } else {
                    config.longitude_set = true;
                }
            }
        }
    }
    if (const JsonValue *zones = field(root, "zones"))
        parse_zones(*zones, &config);
    if (const JsonValue *actions = field(root, "actions"))
        parse_actions(*actions, &config);
    if (invalid != nullptr)
        *invalid = false;
    return config;
}

ShellConfig read_config(const LoaderEnv &env)
{
    ShellConfig config;
    if (env.config_path.empty()) {
        config.missing = true;
        return config;
    }
    if (loader_path_forbidden(env, env.config_path)) {
        config.rejected = true;
        return config;
    }
    const ReadFile file = read_nofollow_file(env.config_path, kConfigCap);
    if (!file.ok) {
        if (file.oversize || file.symlink || file.not_regular)
            config.rejected = true;
        else
            config.missing = true;
        return config;
    }
    bool invalid = false;
    config = parse_config_text(file.bytes, &invalid);
    if (invalid)
        config.invalid = true;
    return config;
}

bool load_manifest(int dirfd, const std::string &directory_id, PluginProgram *program)
{
    if (program == nullptr)
        return false;
    const ReadFile manifest = read_nofollow_at(dirfd, "upquick.json", kManifestCap);
    if (!manifest.ok)
        return false;
    JsonValue root;
    if (!json_parse(manifest.bytes, &root) || root.type != JsonValue::Type::Object)
        return false;
    const JsonValue *id = field(root, "id");
    const JsonValue *slot = field(root, "slot");
    if (id == nullptr || slot == nullptr || id->type != JsonValue::Type::String
        || slot->type != JsonValue::Type::String)
        return false;
    if (!id_ok(id->text) || id->text != directory_id || !slot_ok(slot->text))
        return false;
    program->id = id->text;
    program->slot = slot->text;
    program->entry = "main.js";
    if (const JsonValue *entry = field(root, "entry")) {
        if (entry->type != JsonValue::Type::String || !relative_file(entry->text))
            return false;
        program->entry = entry->text;
    }
    if (const JsonValue *assets = field(root, "assets")) {
        if (assets->type != JsonValue::Type::Array || assets->array.size() > static_cast<std::size_t>(kAssetMax))
            return false;
        for (const JsonValue &asset : assets->array) {
            if (asset.type != JsonValue::Type::String || !png_name(asset.text))
                return false;
            for (const PluginAsset &seen : program->assets) {
                if (seen.name == asset.text)
                    return false;
            }
            PluginAsset stored;
            stored.name = asset.text;
            program->assets.push_back(std::move(stored));
        }
    }
    return true;
}

bool fill_files(int dirfd, PluginProgram *program)
{
    if (program == nullptr)
        return false;
    const ReadFile entry = read_nofollow_at(dirfd, program->entry, kEntryCap);
    if (!entry.ok)
        return false;
    for (PluginAsset &asset : program->assets) {
        const ReadFile png = read_nofollow_at(dirfd, asset.name, kPngCap);
        if (!png.ok || !png_ihdr_ok(png.bytes))
            return false;
        asset.bytes = png.bytes;
    }
    program->source = entry.bytes;
    return true;
}

bool consider_dir(int dirfd, const std::string &id, bool user, std::vector<PluginProgram> *out)
{
    if (out == nullptr || !id_ok(id))
        return false;
    Fd child(open_directory(dirfd, id));
    if (child.get() < 0)
        return false;
    PluginProgram program;
    program.user = user;
    if (!load_manifest(child.get(), id, &program))
        return false;
    if (!fill_files(child.get(), &program))
        return false;
    out->push_back(std::move(program));
    return true;
}

void scan_root(const LoaderEnv &env, const std::string &root, bool user, std::vector<PluginProgram> *out)
{
    if (out == nullptr || root.empty() || loader_path_forbidden(env, root))
        return;
    Fd dir = open_absolute_dir(root);
    if (dir.get() < 0)
        return;
    const int scan = ::dup(dir.get());
    if (scan < 0)
        return;
    DIR *listing = ::fdopendir(scan);
    if (listing == nullptr) {
        ::close(scan);
        return;
    }
    while (const dirent *entry = ::readdir(listing)) {
        const char *name = entry->d_name;
        if (name == nullptr || name[0] == '.')
            continue;
        consider_dir(dir.get(), name, user, out);
    }
    ::closedir(listing);
}

bool candidate_allowed(const PluginProgram &program, const ShellConfig &config)
{
    const bool enabled = listed(config.enabled, program.id);
    const bool disabled = listed(config.disabled, program.id);
    if (enabled && disabled)
        return false;
    if (disabled)
        return false;
    if (program.user)
        return enabled;
    if (default_first_party(program.id))
        return true;
    return enabled;
}

} // namespace

ThemeFile read_theme_file(const LoaderEnv &env, const std::string &path)
{
    ThemeFile result;
    result.snapshot = default_theme(1);
    if (path.empty()) {
        result.read = ThemeRead::Missing;
        return result;
    }
    if (loader_path_forbidden(env, path)) {
        result.read = ThemeRead::Rejected;
        return result;
    }
    const ReadFile file = read_nofollow_file(path, kThemeCap);
    if (!file.ok) {
        result.read = (file.oversize || file.symlink || file.not_regular) ? ThemeRead::Rejected
                                                                          : ThemeRead::Missing;
        return result;
    }
    bool invalid = false;
    result.snapshot = theme_from_text(file.bytes, &invalid);
    result.snapshot.seq = 1;
    result.snapshot.available = true;
    result.read = invalid ? ThemeRead::Invalid : ThemeRead::Applied;
    return result;
}

std::vector<std::string> loader_forbidden_roots(const LoaderEnv &env)
{
    std::vector<std::string> roots;
    const std::string state = !env.xdg_state_home.empty()
        ? env.xdg_state_home
        : (env.home.empty() ? std::string() : env.home + "/.local/state");
    if (!state.empty())
        roots.push_back(state + "/up/plugins");
    roots.emplace_back("/var/lib/up/plugins");
    if (!env.up_state_dir.empty())
        roots.push_back(trim_slash(env.up_state_dir) + "/plugins");
    if (!env.home.empty())
        roots.push_back(env.home + "/.config/up-bundles");
    const std::string data = !env.xdg_data_home.empty()
        ? env.xdg_data_home
        : (env.home.empty() ? std::string() : env.home + "/.local/share");
    if (!data.empty())
        roots.push_back(data + "/up-bundles");
    roots.emplace_back("/usr/local/share/up");
    return roots;
}

bool loader_path_forbidden(const LoaderEnv &env, const std::string &path)
{
    for (const std::string &root : loader_forbidden_roots(env)) {
        if (path_under(path, root))
            return true;
    }
    return false;
}

ReadFile read_nofollow_at(int dirfd, const std::string &name, std::size_t cap)
{
    ReadFile result;
    if (dirfd < 0 || !safe_component(name) || forbidden_entry_name(name)) {
        result.symlink = !safe_component(name) || forbidden_entry_name(name);
        return result;
    }
    const int opened = ::openat(dirfd, name.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (opened < 0) {
        result.symlink = errno == ELOOP;
        return result;
    }
    Fd fd(opened);
    struct stat st;
    if (::fstat(fd.get(), &st) != 0) {
        result.not_regular = true;
        return result;
    }
    if (!S_ISREG(st.st_mode)) {
        result.not_regular = true;
        result.symlink = S_ISLNK(st.st_mode);
        return result;
    }
    if (st.st_size < 0 || static_cast<std::uint64_t>(st.st_size) > cap) {
        result.oversize = true;
        return result;
    }
    const std::size_t size = static_cast<std::size_t>(st.st_size);
    result.bytes.assign(size, '\0');
    std::size_t got = 0;
    while (got < size) {
        const ssize_t n = ::read(fd.get(), result.bytes.data() + got, size - got);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            result.bytes.clear();
            return result;
        }
        if (n == 0)
            break;
        got += static_cast<std::size_t>(n);
    }
    if (got != size) {
        result.bytes.clear();
        return result;
    }
    result.ok = true;
    return result;
}

ReadFile read_nofollow_file(const std::string &absolute, std::size_t cap)
{
    const std::string parent = parent_path(absolute);
    const std::string name = final_component(absolute);
    if (parent.empty() || !safe_component(name)) {
        ReadFile result;
        result.symlink = true;
        return result;
    }
    Fd dir = open_absolute_dir(parent);
    if (dir.get() < 0) {
        ReadFile result;
        // A directory symlink opened with O_DIRECTORY|O_NOFOLLOW is ENOTDIR
        // on Linux. A final symlink is ELOOP. Both are a rejected link.
        result.symlink = errno == ELOOP || errno == ENOTDIR;
        return result;
    }
    return read_nofollow_at(dir.get(), name, cap);
}

bool png_ihdr_ok(const std::string &bytes)
{
    static const unsigned char kSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (bytes.size() < 24)
        return false;
    const auto *raw = reinterpret_cast<const unsigned char *>(bytes.data());
    if (std::memcmp(raw, kSig, 8) != 0)
        return false;
    if (read_be32(raw + 8) != 13)
        return false;
    if (std::memcmp(raw + 12, "IHDR", 4) != 0)
        return false;
    const uint32_t width = read_be32(raw + 16);
    const uint32_t height = read_be32(raw + 20);
    return width >= 1 && width <= static_cast<uint32_t>(kPngMaxEdge) && height >= 1
        && height <= static_cast<uint32_t>(kPngMaxEdge);
}

LoadResult load_plugins(const LoaderEnv &env)
{
    LoadResult result;
    result.config = read_config(env);
    std::vector<PluginProgram> found;
    scan_root(env, env.first_party_root, false, &found);
    scan_root(env, env.user_root, true, &found);

    std::vector<PluginProgram> allowed;
    for (PluginProgram &program : found) {
        if (candidate_allowed(program, result.config))
            allowed.push_back(std::move(program));
    }

    std::vector<std::string> slots;
    for (const PluginProgram &program : allowed) {
        if (!listed(slots, program.slot))
            slots.push_back(program.slot);
    }
    for (const std::string &slot : slots) {
        const PluginProgram *winner = nullptr;
        for (const PluginProgram &program : allowed) {
            if (program.slot != slot)
                continue;
            if (winner == nullptr) {
                winner = &program;
                continue;
            }
            if (program.user != winner->user) {
                if (program.user)
                    winner = &program;
                continue;
            }
            if (program.id < winner->id)
                winner = &program;
        }
        if (winner != nullptr)
            result.plugins.push_back(*winner);
    }
    return result;
}

bool tz_name_ok(const std::string &tz)
{
    return tz_ok(tz);
}
