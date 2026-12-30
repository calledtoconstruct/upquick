#include "data/requests.h"

#include "bar/layout.h"
#include "data/actions.h"
#include "data/json.h"
#include "menu/catalog.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

namespace {

ShellRequest unknown_request()
{
    return {};
}

ShellRequest unbound_request()
{
    ShellRequest request;
    request.kind = RequestKind::Unbound;
    return request;
}

ShellRequest internal_request(const std::string &action, const std::string &detail)
{
    ShellRequest request;
    request.kind = RequestKind::Internal;
    request.argv = {"internal", action, detail};
    return request;
}

ShellRequest spawn_request(std::vector<std::string> argv)
{
    if (argv.empty() || argv_uses_shell(argv))
        return unbound_request();
    ShellRequest request;
    request.kind = RequestKind::Spawn;
    request.argv = std::move(argv);
    return request;
}

std::string root_of(const std::string &up_root)
{
    if (!up_root.empty())
        return up_root;
    return "/usr/local/share/up";
}

std::string script_path(const std::string &up_root, const char *name)
{
    return root_of(up_root) + "/configs/scripts/" + name;
}

std::string config_root(const std::string &home)
{
    const char *xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg != nullptr && xdg[0] != '\0')
        return xdg;
    if (home.empty())
        return {};
    return home + "/.config";
}

std::string config_up(const std::string &home)
{
    const std::string root = config_root(home);
    if (root.empty())
        return {};
    return root + "/up";
}

std::string state_up(const std::string &home)
{
    const char *xdg = std::getenv("XDG_STATE_HOME");
    if (xdg != nullptr && xdg[0] != '\0')
        return std::string(xdg) + "/up";
    if (home.empty())
        return {};
    return home + "/.local/state/up";
}

bool mkdir_p(const std::string &path)
{
    if (path.empty() || path[0] != '/')
        return false;
    std::string current;
    for (std::size_t i = 0; i < path.size(); ++i) {
        current.push_back(path[i]);
        if (path[i] != '/' && i + 1 != path.size())
            continue;
        if (current.size() <= 1)
            continue;
        if (current.back() == '/' && current.size() > 1)
            current.pop_back();
        if (mkdir(current.c_str(), 0700) != 0 && errno != EEXIST)
            return false;
        if (path[i] == '/' && current.back() != '/')
            current.push_back('/');
    }
    return true;
}

std::string read_file(const std::string &path, std::size_t cap)
{
    std::ifstream input(path);
    if (!input)
        return {};
    std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (text.size() > cap)
        text.resize(cap);
    return text;
}

std::string read_tail(const std::string &path, std::size_t cap)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
        return {};
    input.seekg(0, std::ios::end);
    const std::streamoff size = input.tellg();
    if (size <= 0)
        return {};
    std::streamoff start = 0;
    if (static_cast<std::size_t>(size) > cap)
        start = size - static_cast<std::streamoff>(cap);
    input.seekg(start);
    std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (start > 0) {
        const auto nl = text.find('\n');
        if (nl != std::string::npos)
            text.erase(0, nl + 1);
        else
            text.clear();
    }
    return text;
}

std::string trim_copy(std::string text)
{
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' '))
        text.pop_back();
    std::size_t start = 0;
    while (start < text.size() && (text[start] == ' ' || text[start] == '\n' || text[start] == '\r'))
        ++start;
    return text.substr(start);
}

bool write_file(const std::string &path, const std::string &body)
{
    const auto slash = path.rfind('/');
    if (slash == std::string::npos || slash == 0)
        return false;
    if (!mkdir_p(path.substr(0, slash)))
        return false;
    const std::string temporary = path + ".tmp";
    {
        std::ofstream output(temporary, std::ios::trunc);
        if (!output)
            return false;
        output << body;
        if (!output)
            return false;
    }
    if (std::rename(temporary.c_str(), path.c_str()) != 0)
        return false;
    return true;
}

bool slug_ok(const std::string &text)
{
    if (text.empty() || text.size() > 64 || text[0] == '-' || text.find("..") != std::string::npos)
        return false;
    for (unsigned char c : text) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_'
              || c == '-'))
            return false;
    }
    return true;
}

bool one_of(const std::string &text, const char *a, const char *b, const char *c)
{
    return text == a || text == b || text == c;
}

bool hex_digit(unsigned char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

// Twelve hex digits become AA:BB:CC:DD:EE:FF. Colons are not accepted here.
bool bluetooth_colon_mac(const std::string &hex, std::string *mac)
{
    if (mac == nullptr || hex.size() != 12)
        return false;
    std::string out;
    out.reserve(17);
    for (std::size_t i = 0; i < hex.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(hex[i]);
        if (!hex_digit(c))
            return false;
        out.push_back(c >= 'a' && c <= 'f' ? static_cast<char>(c - 32) : static_cast<char>(c));
        if ((i % 2) == 1 && i + 1 != hex.size())
            out.push_back(':');
    }
    *mac = std::move(out);
    return true;
}

struct PowerSettings {
    std::string profile = "balanced";
    std::string lid = "suspend";
};

PowerSettings load_power(const std::string &home)
{
    PowerSettings settings;
    const std::string path = config_up(home);
    if (path.empty())
        return settings;
    JsonValue root;
    if (!json_parse(read_file(path + "/power.json", 8192), &root))
        return settings;
    if (const JsonValue *profile = root.find("profile")) {
        if (profile->type == JsonValue::Type::String
            && one_of(profile->text, "performance", "balanced", "power-saver"))
            settings.profile = profile->text;
    }
    if (const JsonValue *lid = root.find("lid")) {
        if (lid->type == JsonValue::Type::String && one_of(lid->text, "suspend", "lock", "ignore"))
            settings.lid = lid->text;
    }
    return settings;
}

bool save_power(const std::string &home, const PowerSettings &settings)
{
    const std::string path = config_up(home);
    if (path.empty())
        return false;
    JsonWriter writer;
    writer.begin_object();
    writer.key("profile");
    writer.string(settings.profile);
    writer.key("lid");
    writer.string(settings.lid);
    writer.end_object();
    return write_file(path + "/power.json", writer.str() + "\n");
}

std::string lock_theme_name(const std::string &home)
{
    const std::string path = config_up(home);
    if (path.empty())
        return "ink";
    std::string name = read_file(path + "/lock-theme", 64);
    while (!name.empty() && (name.back() == '\n' || name.back() == '\r' || name.back() == ' '))
        name.pop_back();
    if (name == "ink" || name == "paper" || name == "pine" || name == "night" || name == "clock")
        return name;
    return "ink";
}

std::string lock_color(const std::string &theme)
{
    if (theme == "paper")
        return "f4f1ea";
    if (theme == "pine")
        return "1f6b4a";
    if (theme == "night" || theme == "clock")
        return "1e1e2e";
    return "000000";
}

bool provider_ok(const std::string &name)
{
    if (name.empty() || name.size() > 32 || name[0] < 'a' || name[0] > 'z')
        return false;
    for (unsigned char c : name) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'))
            return false;
    }
    return true;
}

bool parse_count(const std::string &text, int *out)
{
    if (text.empty() || text.size() > 9 || out == nullptr)
        return false;
    int value = 0;
    for (unsigned char c : text) {
        if (c < '0' || c > '9')
            return false;
        value = value * 10 + static_cast<int>(c - '0');
    }
    if (value > 100000000)
        return false;
    *out = value;
    return true;
}

struct LedgerEntry {
    long long time = 0;
    std::string provider;
    int tokens = 0;
};

std::vector<LedgerEntry> load_ledger(const std::string &path)
{
    std::vector<LedgerEntry> entries;
    JsonValue root;
    if (!json_parse(read_file(path, 1024 * 1024), &root))
        return entries;
    const JsonValue *list = root.find("entries");
    if (list == nullptr || list->type != JsonValue::Type::Array)
        return entries;
    for (const JsonValue &item : list->array) {
        if (item.type != JsonValue::Type::Object)
            continue;
        const JsonValue *provider = item.find("provider");
        const JsonValue *tokens = item.find("tokens");
        const JsonValue *when = item.find("time");
        if (provider == nullptr || provider->type != JsonValue::Type::String || !provider_ok(provider->text))
            continue;
        if (tokens == nullptr)
            continue;
        LedgerEntry entry;
        entry.provider = provider->text;
        entry.tokens = tokens->as_int(0);
        entry.time = when == nullptr ? 0 : when->as_int(0);
        if (entry.tokens < 0 || entry.tokens > 100000000)
            continue;
        entries.push_back(std::move(entry));
    }
    return entries;
}

bool save_ledger(const std::string &path, const std::vector<LedgerEntry> &entries)
{
    JsonWriter writer;
    writer.begin_object();
    writer.key("entries");
    writer.begin_array();
    for (const LedgerEntry &entry : entries) {
        writer.begin_object();
        writer.key("time");
        writer.integer(entry.time);
        writer.key("provider");
        writer.string(entry.provider);
        writer.key("tokens");
        writer.integer(entry.tokens);
        writer.end_object();
    }
    writer.end_array();
    writer.end_object();
    return write_file(path, writer.str() + "\n");
}

bool bar_slot(const std::string &id)
{
    return id == "cpu" || id == "memory" || id == "filesystem" || id == "network" || id == "monitors"
        || id == "bluetooth" || id == "volume" || id == "battery" || id == "weather" || id == "world-clock"
        || id == "date";
}

std::vector<std::string> builtin_order()
{
    return {"cpu", "memory", "filesystem", "network", "monitors", "bluetooth", "volume", "battery", "weather",
            "world-clock", "date"};
}

std::vector<std::string> read_order(const std::string &text)
{
    std::vector<std::string> order;
    std::string line;
    for (std::size_t i = 0; i <= text.size(); ++i) {
        if (i != text.size() && text[i] != '\n') {
            if (text[i] != '\r')
                line.push_back(text[i]);
            continue;
        }
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t'))
            line.pop_back();
        std::size_t start = 0;
        while (start < line.size() && (line[start] == ' ' || line[start] == '\t'))
            ++start;
        std::string item = line.substr(start);
        line.clear();
        const auto space = item.find_first_of(" \t");
        if (space != std::string::npos)
            item.resize(space);
        if (!bar_slot(item))
            continue;
        bool seen = false;
        for (const std::string &have : order) {
            if (have == item)
                seen = true;
        }
        if (!seen)
            order.push_back(item);
    }
    for (const std::string &id : builtin_order()) {
        bool seen = false;
        for (const std::string &have : order) {
            if (have == id)
                seen = true;
        }
        if (!seen)
            order.push_back(id);
    }
    return order;
}

bool move_bar(const std::string &home, const std::string &detail)
{
    const auto plus = detail.rfind('+');
    if (plus == std::string::npos || plus == 0 || plus + 1 >= detail.size())
        return false;
    const std::string id = detail.substr(0, plus);
    const std::string direction = detail.substr(plus + 1);
    if (!bar_slot(id) || (direction != "left" && direction != "right"))
        return false;
    const std::string root = config_root(home);
    if (root.empty())
        return false;
    const std::string path = root + "/upquick/bar-order";
    std::vector<std::string> order = read_order(read_file(path, 4096));
    int index = -1;
    for (std::size_t i = 0; i < order.size(); ++i) {
        if (order[i] == id)
            index = static_cast<int>(i);
    }
    if (index < 0)
        return false;
    if (direction == "left" && index > 0)
        std::swap(order[static_cast<std::size_t>(index)], order[static_cast<std::size_t>(index - 1)]);
    if (direction == "right" && index + 1 < static_cast<int>(order.size()))
        std::swap(order[static_cast<std::size_t>(index)], order[static_cast<std::size_t>(index + 1)]);
    std::string body;
    for (const std::string &item : order)
        body += item + "\n";
    return write_file(path, body);
}

std::string resolve_desktop(const std::string &home, const std::string &data_dirs, const std::string &id)
{
    if (id.empty() || id.size() > 128 || id[0] == '-' || id.find("..") != std::string::npos)
        return {};
    for (unsigned char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.'
            || c == '_' || c == '+' || c == '-';
        if (!ok)
            return {};
    }
    std::vector<std::string> dirs;
    if (!home.empty())
        dirs.push_back(home + "/.local/share/applications");
    std::string listed = data_dirs.empty() ? std::string("/usr/local/share:/usr/share") : data_dirs;
    std::string dir;
    for (std::size_t i = 0; i <= listed.size(); ++i) {
        if (i == listed.size() || listed[i] == ':') {
            if (!dir.empty())
                dirs.push_back(dir + "/applications");
            dir.clear();
        } else {
            dir.push_back(listed[i]);
        }
    }
    for (const std::string &folder : dirs) {
        const std::string path = folder + "/" + id + ".desktop";
        struct stat st;
        if (stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode))
            return path;
    }
    return {};
}

std::string unescape_dbus(const std::string &text)
{
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            const char next = text[i + 1];
            if (next == '"' || next == '\\') {
                out.push_back(next);
                ++i;
                continue;
            }
            if (next == 'n') {
                out.push_back('\n');
                ++i;
                continue;
            }
            if (next == 't') {
                out.push_back('\t');
                ++i;
                continue;
            }
            if (next == 'r') {
                out.push_back('\r');
                ++i;
                continue;
            }
        }
        out.push_back(text[i]);
    }
    return out;
}

std::vector<std::string> dbus_strings(const std::string &text)
{
    std::vector<std::string> values;
    std::string line;
    for (std::size_t i = 0; i <= text.size(); ++i) {
        if (i != text.size() && text[i] != '\n') {
            line.push_back(text[i]);
            continue;
        }
        const auto marker = line.find("string \"");
        if (marker != std::string::npos) {
            std::string value;
            bool closed = false;
            for (std::size_t at = marker + 8; at < line.size(); ++at) {
                if (line[at] == '\\' && at + 1 < line.size()) {
                    value.push_back(line[at]);
                    value.push_back(line[at + 1]);
                    ++at;
                    continue;
                }
                if (line[at] == '"') {
                    closed = true;
                    break;
                }
                value.push_back(line[at]);
            }
            if (closed)
                values.push_back(unescape_dbus(value));
        }
        line.clear();
    }
    return values;
}

std::string json_string_field(const JsonValue &root, const char *key)
{
    const JsonValue *value = root.find(key);
    if (value == nullptr || value->type != JsonValue::Type::String)
        return {};
    return value->text;
}

} // namespace

bool request_action_ok(const std::string &action)
{
    if (action.empty() || action.size() > 64)
        return false;
    for (unsigned char c : action) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'))
            return false;
    }
    return true;
}

bool take_plan_word(const std::string &plan, std::size_t &index, std::string &word)
{
    while (index < plan.size() && plan[index] == ' ')
        ++index;
    if (index >= plan.size())
        return false;
    const std::size_t start = index;
    while (index < plan.size() && plan[index] != ' ')
        ++index;
    word = plan.substr(start, index - start);
    return true;
}

bool plan_count_ok(const std::string &value)
{
    return value == "10" || (value.size() == 1 && value[0] >= '1' && value[0] <= '9');
}

bool place_side_ok(const std::string &side)
{
    return side == "left" || side == "right" || side == "above" || side == "below" || side == "nw" || side == "n"
        || side == "ne" || side == "w" || side == "c" || side == "e" || side == "sw" || side == "s" || side == "se";
}

bool commit_plan_ok(const std::string &plan)
{
    std::size_t index = 0;
    std::string word;
    bool any = false;
    while (take_plan_word(plan, index, word)) {
        any = true;
        if (word == "mode") {
            if (!take_plan_word(plan, index, word))
                return false;
            if (word != "separate" && word != "single")
                return false;
        } else if (word == "count") {
            std::string name;
            std::string number;
            if (!take_plan_word(plan, index, name) || !take_plan_word(plan, index, number))
                return false;
            if (!screen_name_ok(name) || !plan_count_ok(number))
                return false;
        } else if (word == "role") {
            if (!take_plan_word(plan, index, word))
                return false;
            if (word == "extend")
                continue;
            if (word != "mirror" && word != "single")
                return false;
            std::string name;
            if (!take_plan_word(plan, index, name) || !screen_name_ok(name))
                return false;
        } else if (word == "place") {
            std::string name;
            std::string side;
            if (!take_plan_word(plan, index, name) || !take_plan_word(plan, index, side))
                return false;
            if (!screen_name_ok(name))
                return false;
            if (!place_side_ok(side))
                return false;
        } else if (word == "disable" || word == "enable") {
            std::string name;
            if (!take_plan_word(plan, index, name) || !screen_name_ok(name))
                return false;
        } else
            return false;
    }
    return any;
}

bool request_detail_ok(const std::string &detail)
{
    if (detail.size() > 256)
        return false;
    if (detail.empty())
        return true;
    if (detail[0] == '-' || detail.find("..") != std::string::npos)
        return false;
    for (unsigned char c : detail) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' '
            || c == '.' || c == '_' || c == '+' || c == '-';
        if (!ok)
            return false;
    }
    return true;
}

bool request_payload_ok(const std::string &action, const std::string &detail)
{
    if (action == "pick-choose") {
        if (detail.empty() || detail.size() > 1024)
            return false;
        for (unsigned char c : detail) {
            if (c < 32 || c == 127)
                return false;
        }
        return true;
    }
    if (action == "monitor-keep") {
        if (detail.size() > 2048)
            return false;
        if (detail.empty())
            return true;
        if (detail[0] == '-' || detail.find("..") != std::string::npos)
            return false;
        for (unsigned char c : detail) {
            const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' '
                || c == '.' || c == '_' || c == '+' || c == '-';
            if (!ok)
                return false;
        }
        return true;
    }
    if (action == "apply-wallpaper") {
        if (detail.empty())
            return true;
        if (detail.size() > 1024 || detail.find("..") != std::string::npos)
            return false;
        if (detail[0] == '-')
            return false;
        for (unsigned char c : detail) {
            if (c < 32 || c == 127)
                return false;
        }
        return true;
    }
    return request_detail_ok(detail);
}

std::string live_power_profile()
{
    std::string text = capture_stdout({"powerprofilesctl", "get"});
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' '))
        text.pop_back();
    if (one_of(text, "performance", "balanced", "power-saver"))
        return text;
    return {};
}

std::string power_state_json(const std::string &home)
{
    PowerSettings settings = load_power(home);
    const std::string live = live_power_profile();
    if (!live.empty())
        settings.profile = live;
    JsonWriter writer;
    writer.begin_object();
    writer.key("profile");
    writer.string(settings.profile);
    writer.key("lid");
    writer.string(settings.lid);
    writer.end_object();
    return writer.str();
}

std::string lock_state_json(const std::string &home)
{
    JsonWriter writer;
    writer.begin_object();
    writer.key("theme");
    writer.string(lock_theme_name(home));
    writer.end_object();
    return writer.str();
}

std::string notifications_state_json(const std::string &home)
{
    JsonWriter writer;
    writer.begin_object();
    writer.key("items");
    writer.begin_array();
    const std::string path = state_up(home);
    if (!path.empty()) {
        const std::string text = read_tail(path + "/notifications.jsonl", 1024 * 1024);
        std::vector<JsonValue> rows;
        std::string line;
        for (std::size_t i = 0; i <= text.size(); ++i) {
            if (i != text.size() && text[i] != '\n') {
                line.push_back(text[i]);
                continue;
            }
            if (!line.empty()) {
                JsonValue row;
                if (json_parse(line, &row) && row.type == JsonValue::Type::Object)
                    rows.push_back(std::move(row));
            }
            line.clear();
        }
        const std::size_t begin = rows.size() > 40 ? rows.size() - 40 : 0;
        for (std::size_t i = begin; i < rows.size(); ++i) {
            writer.begin_object();
            writer.key("app");
            writer.string(json_string_field(rows[i], "app"));
            writer.key("summary");
            writer.string(json_string_field(rows[i], "summary"));
            writer.key("body");
            writer.string(json_string_field(rows[i], "body"));
            writer.end_object();
        }
    }
    writer.end_array();
    writer.end_object();
    return writer.str();
}

std::string clipboard_state_json(const std::string &home)
{
    JsonWriter writer;
    writer.begin_object();
    writer.key("items");
    writer.begin_array();
    const std::string path = state_up(home);
    if (!path.empty()) {
        const std::string text = read_tail(path + "/clipboard.jsonl", 256 * 1024);
        std::vector<JsonValue> rows;
        std::string line;
        for (std::size_t i = 0; i <= text.size(); ++i) {
            if (i != text.size() && text[i] != '\n') {
                line.push_back(text[i]);
                continue;
            }
            if (!line.empty()) {
                JsonValue row;
                if (json_parse(line, &row) && row.type == JsonValue::Type::Object)
                    rows.push_back(std::move(row));
            }
            line.clear();
        }
        const std::size_t begin = rows.size() > 20 ? rows.size() - 20 : 0;
        for (std::size_t i = rows.size(); i > begin; --i) {
            writer.begin_object();
            writer.key("text");
            writer.string(json_string_field(rows[i - 1], "text"));
            writer.end_object();
        }
    }
    writer.end_array();
    writer.end_object();
    return writer.str();
}

std::string ai_state_json(const std::string &home)
{
    JsonWriter writer;
    writer.begin_object();
    writer.key("rows");
    writer.begin_array();
    const std::string path = state_up(home);
    if (!path.empty()) {
        const long long now = static_cast<long long>(std::time(nullptr));
        const long long window = 7LL * 24LL * 60LL * 60LL;
        std::vector<std::pair<std::string, long long>> totals;
        for (const LedgerEntry &entry : load_ledger(path + "/ai-usage.json")) {
            if (entry.time < now - window)
                continue;
            bool found = false;
            for (std::pair<std::string, long long> &row : totals) {
                if (row.first == entry.provider) {
                    row.second += entry.tokens;
                    found = true;
                }
            }
            if (!found)
                totals.push_back({entry.provider, entry.tokens});
        }
        std::sort(totals.begin(), totals.end(),
                  [](const std::pair<std::string, long long> &left, const std::pair<std::string, long long> &right) {
                      if (left.second != right.second)
                          return left.second > right.second;
                      return left.first < right.first;
                  });
        for (const std::pair<std::string, long long> &row : totals) {
            writer.begin_object();
            writer.key("provider");
            writer.string(row.first);
            writer.key("tokens");
            writer.integer(row.second);
            writer.end_object();
        }
    }
    writer.end_array();
    writer.end_object();
    return writer.str();
}

bool parse_notify_block(const std::string &text, std::string *app, std::string *summary, std::string *body)
{
    if (text.find("member=Notify") == std::string::npos)
        return false;
    const std::vector<std::string> values = dbus_strings(text);
    if (values.size() < 4)
        return false;
    if (app != nullptr)
        *app = values[0];
    if (summary != nullptr)
        *summary = values[2];
    if (body != nullptr)
        *body = values[3];
    return true;
}

bool append_notification(const std::string &home, const std::string &app, const std::string &summary,
                         const std::string &body)
{
    const std::string folder = state_up(home);
    if (folder.empty())
        return false;
    if (!mkdir_p(folder))
        return false;
    const std::string lock_path = folder + "/notifications.lock";
    const int lock_fd = open(lock_path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (lock_fd < 0)
        return false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2000);
    bool locked = false;
    for (;;) {
        if (flock(lock_fd, LOCK_EX | LOCK_NB) == 0) {
            locked = true;
            break;
        }
        if (errno != EWOULDBLOCK && errno != EAGAIN)
            break;
        if (std::chrono::steady_clock::now() >= deadline)
            break;
        const struct timespec step{0, 20 * 1000 * 1000};
        nanosleep(&step, nullptr);
    }
    if (!locked) {
        close(lock_fd);
        return false;
    }
    struct NotificationLock {
        int fd;
        ~NotificationLock()
        {
            if (fd >= 0) {
                flock(fd, LOCK_UN);
                close(fd);
            }
        }
    } held{lock_fd};
    const std::string path = folder + "/notifications.jsonl";
    const long long now = static_cast<long long>(std::time(nullptr));
    const std::string existing = read_tail(path, 1024 * 1024);
    std::string last;
    std::string line;
    for (std::size_t i = 0; i <= existing.size(); ++i) {
        if (i != existing.size() && existing[i] != '\n') {
            line.push_back(existing[i]);
            continue;
        }
        if (!line.empty())
            last = line;
        line.clear();
    }
    JsonValue previous;
    if (json_parse(last, &previous) && previous.type == JsonValue::Type::Object) {
        const long long then = previous.find("time") == nullptr ? 0 : previous.find("time")->as_int(0);
        if (json_string_field(previous, "summary") == summary && json_string_field(previous, "body") == body
            && now - then < 2)
            return true;
    }
    JsonWriter writer;
    writer.begin_object();
    writer.key("time");
    writer.integer(now);
    writer.key("app");
    writer.string(app.empty() ? "Up" : app);
    writer.key("summary");
    writer.string(summary);
    writer.key("body");
    writer.string(body);
    writer.end_object();
    const std::string row = writer.str() + "\n";
    struct stat st;
    if (stat(path.c_str(), &st) != 0)
        return write_file(path, row);
    if (st.st_size > 1024 * 1024)
        return write_file(path, existing + row);
    std::ofstream out(path, std::ios::app);
    if (!out)
        return write_file(path, existing + row);
    out << row;
    return static_cast<bool>(out);
}

bool run_wait(const std::vector<std::string> &argv)
{
    if (argv.empty() || argv_uses_shell(argv))
        return false;
    std::vector<char *> ptrs;
    ptrs.reserve(argv.size() + 1);
    for (const std::string &arg : argv)
        ptrs.push_back(const_cast<char *>(arg.c_str()));
    ptrs.push_back(nullptr);
    pid_t pid = 0;
    if (posix_spawnp(&pid, argv[0].c_str(), nullptr, nullptr, ptrs.data(), environ) != 0)
        return false;
    int status = 0;
    if (waitpid(pid, &status, 0) < 0)
        return false;
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

bool apply_lid_choice(const std::string &detail)
{
    if (access("/usr/local/bin/up-apply-lid", X_OK) == 0)
        return run_wait({"sudo", "-n", "/usr/local/bin/up-apply-lid", detail});
    return run_wait({"up-apply-lid", detail});
}

// canonical_desk_mode lives with the bar. Reading still does not rewrite the file.
bool desk_name_text_ok(const std::string &text)
{
    if (text.empty() || text.size() > 24)
        return false;
    for (unsigned char c : text) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' '
            || c == '-';
        if (!ok)
            return false;
    }
    return true;
}

// Primary outputs first, then the others, each in the order the JSON listed them.
std::vector<std::string> desk_output_names(const std::string &screens)
{
    std::vector<std::string> primary;
    std::vector<std::string> rest;
    JsonValue root;
    if (!json_parse(screens, &root) || root.type != JsonValue::Type::Object)
        return primary;
    const JsonValue *list = root.find("outputs");
    if (list == nullptr || list->type != JsonValue::Type::Array)
        return primary;
    for (const JsonValue &item : list->array) {
        if (item.type != JsonValue::Type::Object)
            continue;
        std::string name;
        if (const JsonValue *field = item.find("name")) {
            if (field->type == JsonValue::Type::String)
                name = field->text;
        }
        if (!screen_name_ok(name))
            continue;
        bool enabled = true;
        if (const JsonValue *field = item.find("enabled"))
            enabled = field->as_bool(true);
        if (!enabled)
            continue;
        bool is_primary = false;
        if (const JsonValue *field = item.find("primary"))
            is_primary = field->as_bool(false);
        if (is_primary)
            primary.push_back(std::move(name));
        else
            rest.push_back(std::move(name));
    }
    primary.insert(primary.end(), rest.begin(), rest.end());
    // A mirrored clone shares the kept screen's rectangle and is not a second desk.
    std::vector<std::string> kept;
    std::vector<std::string> rects;
    for (const std::string &name : primary) {
        std::string rect;
        for (const JsonValue &item : list->array) {
            if (item.type != JsonValue::Type::Object)
                continue;
            const JsonValue *field = item.find("name");
            if (field == nullptr || field->type != JsonValue::Type::String || field->text != name)
                continue;
            const JsonValue *width = item.find("width");
            const JsonValue *height = item.find("height");
            const JsonValue *x = item.find("x");
            const JsonValue *y = item.find("y");
            if (width == nullptr || height == nullptr || x == nullptr || y == nullptr)
                break;
            if (width->type != JsonValue::Type::Number || height->type != JsonValue::Type::Number
                || x->type != JsonValue::Type::Number || y->type != JsonValue::Type::Number)
                break;
            if (width->as_int(0) <= 0 || height->as_int(0) <= 0)
                break;
            rect = std::to_string(x->as_int(0)) + "," + std::to_string(y->as_int(0)) + ","
                + std::to_string(width->as_int(0)) + "," + std::to_string(height->as_int(0));
            break;
        }
        if (!rect.empty()) {
            bool seen = false;
            for (const std::string &prior : rects) {
                if (prior == rect) {
                    seen = true;
                    break;
                }
            }
            if (seen)
                continue;
            rects.push_back(rect);
        }
        kept.push_back(name);
    }
    return kept;
}

// A saved line is used only when it has one count per output, each at least 1, summing to the pool.
std::vector<int> saved_desk_split(const std::string &folder, int outputs)
{
    std::vector<int> counts;
    if (folder.empty() || outputs <= 0)
        return counts;
    const std::string text = read_file(folder + "/desk-split", 256);
    std::string line;
    for (char c : text) {
        if (c == '\n')
            break;
        if (c != '\r')
            line.push_back(c);
    }
    std::string token;
    auto flush = [&]() {
        if (token.empty())
            return;
        int value = 0;
        bool digits = true;
        for (char digit : token) {
            if (digit < '0' || digit > '9') {
                digits = false;
                break;
            }
            value = value * 10 + (digit - '0');
            if (value > 20) {
                digits = false;
                break;
            }
        }
        counts.push_back(digits ? value : -1);
        token.clear();
    };
    for (char c : line) {
        if (c == ' ' || c == '\t')
            flush();
        else
            token.push_back(c);
    }
    flush();
    if (static_cast<int>(counts.size()) != outputs) {
        counts.clear();
        return counts;
    }
    int sum = 0;
    for (int value : counts) {
        if (value < 1)
            return {};
        sum += value;
    }
    if (sum != desk_pool(outputs))
        return {};
    return counts;
}

std::string desk_names_json(const std::string &folder)
{
    std::string names[100];
    bool have[100] = {};
    if (!folder.empty()) {
        const std::string text = read_file(folder + "/desk-names", 8192);
        std::string line;
        for (std::size_t i = 0; i <= text.size(); ++i) {
            if (i != text.size() && text[i] != '\n') {
                if (text[i] != '\r')
                    line.push_back(text[i]);
                continue;
            }
            const std::string row = trim_copy(line);
            line.clear();
            const std::size_t space = row.find(' ');
            if (space == std::string::npos || space == 0 || space > 2)
                continue;
            const std::string key = row.substr(0, space);
            int index = 0;
            bool digits = true;
            for (char c : key) {
                if (c < '0' || c > '9') {
                    digits = false;
                    break;
                }
                index = index * 10 + (c - '0');
            }
            if (!digits || std::to_string(index) != key || !desk_name_index_ok(index))
                continue;
            const std::string label = trim_copy(row.substr(space + 1));
            if (!desk_name_text_ok(label))
                continue;
            names[index] = label;
            have[index] = true;
        }
    }
    std::string json = "{";
    bool first = true;
    for (int i = 1; i <= 99; ++i) {
        if (!have[i])
            continue;
        if (!first)
            json += ',';
        first = false;
        json += '"';
        json += std::to_string(i);
        json += "\":\"";
        json += json_escape(names[i]);
        json += '"';
    }
    json += '}';
    return json;
}

bool desk_editing_on(const std::string &folder)
{
    if (folder.empty())
        return false;
    return read_file(folder + "/desk-editing", 64).find('1') != std::string::npos;
}

bool desk_cell_ok(const std::string &cell)
{
    return cell == "nw" || cell == "n" || cell == "ne" || cell == "w" || cell == "c" || cell == "e"
        || cell == "sw" || cell == "s" || cell == "se";
}

std::vector<std::pair<std::string, std::string>> saved_desk_cells(const std::string &folder)
{
    std::vector<std::pair<std::string, std::string>> cells;
    if (folder.empty())
        return cells;
    const std::string text = read_file(folder + "/desk-cells", 8192);
    std::string line;
    for (std::size_t i = 0; i <= text.size(); ++i) {
        if (i != text.size() && text[i] != '\n') {
            if (text[i] != '\r')
                line.push_back(text[i]);
            continue;
        }
        const std::string row = trim_copy(line);
        line.clear();
        const std::size_t first = row.find(' ');
        if (first == std::string::npos || first == 0)
            continue;
        const std::size_t second = row.find(' ', first + 1);
        if (second == std::string::npos || second == first + 1)
            continue;
        const std::string name = row.substr(0, first);
        const std::string cell = row.substr(first + 1, second - first - 1);
        const std::string state = row.substr(second + 1);
        if (!screen_name_ok(name) || !desk_cell_ok(cell) || (state != "on" && state != "off"))
            continue;
        cells.emplace_back(name, cell);
    }
    return cells;
}

std::string cell_for_output(const std::vector<std::pair<std::string, std::string>> &cells, const std::string &name)
{
    for (const auto &entry : cells) {
        if (entry.first == name)
            return entry.second;
    }
    return {};
}

void write_json_value(JsonWriter &writer, const JsonValue &value)
{
    switch (value.type) {
    case JsonValue::Type::Null:
        writer.null();
        break;
    case JsonValue::Type::Bool:
        writer.boolean(value.boolean);
        break;
    case JsonValue::Type::Number:
        writer.integer(static_cast<long long>(value.number));
        break;
    case JsonValue::Type::String:
        writer.string(value.text);
        break;
    case JsonValue::Type::Array:
        writer.begin_array();
        for (const JsonValue &item : value.array)
            write_json_value(writer, item);
        writer.end_array();
        break;
    case JsonValue::Type::Object:
        writer.begin_object();
        for (const auto &entry : value.object) {
            writer.key(entry.first);
            write_json_value(writer, entry.second);
        }
        writer.end_object();
        break;
    }
}

std::string screens_with_cells(const std::string &screens, const std::string &folder)
{
    const std::vector<std::pair<std::string, std::string>> cells = saved_desk_cells(folder);
    if (cells.empty())
        return screens;
    JsonValue root;
    if (!json_parse(screens, &root) || root.type != JsonValue::Type::Object)
        return screens;
    const JsonValue *list = root.find("outputs");
    if (list == nullptr || list->type != JsonValue::Type::Array)
        return screens;
    JsonWriter writer;
    writer.begin_object();
    for (const auto &entry : root.object) {
        writer.key(entry.first);
        if (entry.first != "outputs" || entry.second.type != JsonValue::Type::Array) {
            write_json_value(writer, entry.second);
            continue;
        }
        writer.begin_array();
        for (const JsonValue &item : entry.second.array) {
            if (item.type != JsonValue::Type::Object) {
                write_json_value(writer, item);
                continue;
            }
            std::string name;
            if (const JsonValue *field = item.find("name")) {
                if (field->type == JsonValue::Type::String)
                    name = field->text;
            }
            const std::string cell = cell_for_output(cells, name);
            writer.begin_object();
            bool wrote_cell = false;
            for (const auto &field : item.object) {
                writer.key(field.first);
                write_json_value(writer, field.second);
                if (field.first == "name" && !cell.empty()) {
                    writer.key("cell");
                    writer.string(cell);
                    wrote_cell = true;
                }
            }
            if (!cell.empty() && !wrote_cell) {
                writer.key("cell");
                writer.string(cell);
            }
            writer.end_object();
        }
        writer.end_array();
    }
    writer.end_object();
    return writer.str();
}

std::string attach_desk(const std::string &screens, const std::string &home)
{
    if (screens.empty() || screens.back() != '}')
        return screens;
    const std::string folder = config_up(home);
    const std::string with_cells = screens_with_cells(screens, folder);
    std::string saved;
    if (!folder.empty())
        saved = trim_copy(read_file(folder + "/desk-mode", 32));
    const std::string mode = canonical_desk_mode(saved);
    const std::vector<std::string> outputs = desk_output_names(with_cells);
    std::vector<int> split = saved_desk_split(folder, static_cast<int>(outputs.size()));
    if (split.empty())
        split = equal_split(static_cast<int>(outputs.size()));
    if (with_cells.empty() || with_cells.back() != '}')
        return screens;
    std::string out = with_cells;
    out.pop_back();
    out += ",\"mode\":\"";
    out += mode;
    out += "\",\"split\":[";
    for (std::size_t i = 0; i < split.size(); ++i) {
        if (i != 0)
            out += ',';
        out += std::to_string(split[i]);
    }
    out += "],\"nightLight\":";
    std::string night;
    if (!folder.empty())
        night = trim_copy(read_file(folder + "/night-light", 8));
    out += night == "on" ? "true" : "false";
    out += ",\"names\":";
    out += desk_names_json(folder);
    if (desk_editing_on(folder))
        out += ",\"editing\":true";
    if (!folder.empty()) {
        const std::string place_error = trim_copy(read_file(folder + "/desk-place-error", 256));
        if (!place_error.empty()) {
            out += ",\"placeError\":\"";
            out += json_escape(place_error);
            out += '"';
        }
    }
    out += '}';
    return out;
}

std::string installed_up_version(const std::string &up_root)
{
    const std::string path = root_of(up_root) + "/version";
    std::ifstream in(path);
    if (!in)
        return {};
    std::string line;
    std::getline(in, line);
    if (!line.empty() && line.back() == '\r')
        line.pop_back();
    std::size_t begin = 0;
    std::size_t end = line.size();
    while (begin < end && (line[begin] == ' ' || line[begin] == '\t'))
        ++begin;
    while (end > begin && (line[end - 1] == ' ' || line[end - 1] == '\t'))
        --end;
    line = line.substr(begin, end - begin);
    if (line.empty() || line.size() > 80)
        return {};
    for (unsigned char c : line) {
        if (c < 32 || c > 126)
            return {};
    }
    return line;
}

ShellRequest shell_request(const std::string &action, const std::string &detail, const std::string &home,
                           const std::string &up_root, const std::string &data_dirs)
{
    if (!request_action_ok(action) || !request_payload_ok(action, detail))
        return unknown_request();
    const std::string root = root_of(up_root);
    if (action == "launch-app") {
        const std::string path = resolve_desktop(home, data_dirs, detail);
        if (path.empty())
            return unbound_request();
        return spawn_request({"dex", "--term", "alacritty", path});
    }
    if (action == "screenshot")
        return spawn_request({script_path(root, "screenshot.sh")});
    if (action == "screen-record")
        return spawn_request({"up-screen-record"});
    if (action == "color-picker")
        return spawn_request({"gpick"});
    if (action == "help")
        return spawn_request({"up-help"});
    if (action == "version")
        return spawn_request({"up-version", "--notify"});
    if (action == "quick-start")
        return spawn_request({"alacritty", "-e", script_path(root, "quickstart.sh")});
    if (action == "set-theme") {
        if (!slug_ok(detail))
            return unbound_request();
        return spawn_request({script_path(root, "switch-theme.sh"), "--theme", detail});
    }
    if (action == "set-font") {
        if (!font_choice(detail))
            return unbound_request();
        return spawn_request({script_path(root, "font-chooser.sh"), "--font", detail});
    }
    if (action == "choose-wallpaper") {
        if (!detail.empty())
            return unbound_request();
        return internal_request(action, detail);
    }
    if (action == "apply-wallpaper") {
        if (detail.empty())
            return unbound_request();
        return spawn_request({"up-select-desktop-image", "--image", detail});
    }
    if (action == "random-wallpaper")
        return spawn_request({"up-random-desktop-image"});
    if (action == "audio")
        return spawn_request({"pavucontrol"});
    if (action == "wifi")
        return spawn_request({"nm-connection-editor"});
    if (action == "bluetooth")
        return internal_request("open-plugin", "bluetooth");
    if (action == "printers")
        return spawn_request({"system-config-printer"});
    if (action == "scanner")
        return spawn_request({"simple-scan"});
    if (action == "bluetooth-power") {
        if (detail != "on" && detail != "off")
            return unbound_request();
        return spawn_request({"bluetoothctl", "power", detail});
    }
    if (action == "bluetooth-connect" || action == "bluetooth-disconnect") {
        std::string mac;
        if (!bluetooth_colon_mac(detail, &mac))
            return unbound_request();
        const char *verb = action == "bluetooth-connect" ? "connect" : "disconnect";
        return spawn_request({"bluetoothctl", verb, mac});
    }
    if (action == "night-light") {
        if (detail.empty())
            return spawn_request({"up-night-light"});
        if (detail != "on" && detail != "off")
            return unbound_request();
        return spawn_request({"up-night-light", detail == "on" ? "--on" : "--off"});
    }
    if (action == "clipboard-copy") {
        if (detail.empty() || detail.size() > 2)
            return unbound_request();
        for (unsigned char c : detail) {
            if (c < '0' || c > '9')
                return unbound_request();
        }
        return spawn_request({"up-clipboard", "copy", detail});
    }
    if (action == "display-scale") {
        if (detail.empty())
            return internal_request("open-plugin", "monitors");
        const auto split = detail.find(' ');
        if (split == std::string::npos || split == 0 || split + 1 >= detail.size())
            return unbound_request();
        const std::string output = detail.substr(0, split);
        const std::string factor = detail.substr(split + 1);
        if (!screen_name_ok(output))
            return unbound_request();
        const char *scale = nullptr;
        if (factor == "1" || factor == "1.0")
            scale = "1x1";
        else if (factor == "1.25")
            scale = "0.8x0.8";
        else if (factor == "1.6")
            scale = "0.625x0.625";
        else if (factor == "2" || factor == "2.0")
            scale = "0.5x0.5";
        else if (factor == "3" || factor == "3.0")
            scale = "0.333333x0.333333";
        else if (factor == "4" || factor == "4.0")
            scale = "0.25x0.25";
        if (scale == nullptr)
            return unbound_request();
        return spawn_request({"xrandr", "--output", output, "--scale", scale});
    }
    if (action == "monitor-place") {
        const auto split = detail.find(' ');
        if (split == std::string::npos || split == 0 || split + 1 >= detail.size())
            return unbound_request();
        const std::string output = detail.substr(0, split);
        const std::string side = detail.substr(split + 1);
        if (!screen_name_ok(output))
            return unbound_request();
        if (!place_side_ok(side))
            return unbound_request();
        return spawn_request({"/usr/local/bin/up-desk", "place", output, side});
    }
    if (action == "monitor-enable") {
        const auto split = detail.find(' ');
        if (split == std::string::npos || split == 0 || split + 1 >= detail.size())
            return unbound_request();
        const std::string output = detail.substr(0, split);
        const std::string state = detail.substr(split + 1);
        if (!screen_name_ok(output) || (state != "on" && state != "off"))
            return unbound_request();
        return spawn_request({"/usr/local/bin/up-desk", state == "on" ? "enable" : "disable", output});
    }
    if (action == "monitor-role") {
        if (detail == "extend")
            return spawn_request({"/usr/local/bin/up-desk", "role", "extend"});
        const auto split = detail.find(' ');
        if (split == std::string::npos || split == 0 || split + 1 >= detail.size())
            return unbound_request();
        const std::string verb = detail.substr(0, split);
        const std::string output = detail.substr(split + 1);
        if ((verb != "mirror" && verb != "single") || !screen_name_ok(output))
            return unbound_request();
        return spawn_request({"/usr/local/bin/up-desk", "role", verb, output});
    }
    if (action == "workspace-mode") {
        if (detail != "separate" && detail != "single")
            return unbound_request();
        return spawn_request({"/usr/local/bin/up-desk", "mode", detail});
    }
    if (action == "monitor-keep") {
        if (detail.empty())
            return spawn_request({"/usr/local/bin/up-desk", "keep"});
        if (!commit_plan_ok(detail))
            return unbound_request();
        return spawn_request({"/usr/local/bin/up-desk", "commit", detail});
    }
    if (action == "monitor-revert")
        return spawn_request({"/usr/local/bin/up-desk", "revert"});
    if (action == "idle-lock")
        return spawn_request({"up-idle-lock"});
    if (action == "ready-sound")
        return spawn_request({"up-ready-sound"});
    if (action == "login-screen")
        return spawn_request({"lightdm-gtk-greeter-settings"});
    if (action == "snapshots")
        return spawn_request({"timeshift-gtk"});
    if (action == "fingerprint")
        return spawn_request({"alacritty", "-e", "up-fingerprint"});
    if (action == "agent")
        return spawn_request({"up-default-agent-pick"});
    if (action == "crash-capture")
        return spawn_request({"alacritty", "-e", "up-toggle-crash-capture"});
    if (action == "install-vscode")
        return spawn_request({"alacritty", "-e", "up-install-vscode"});
    if (action == "install-cline")
        return spawn_request({"alacritty", "-e", "up-install-vscode", "--with-cline"});
    if (action == "install-ghcup")
        return spawn_request({"alacritty", "-e", "up-install-ghcup"});
    if (action == "install-hls")
        return spawn_request({"alacritty", "-e", "up-install-ghcup", "--with-hls"});
    if (action == "pkg-install" || action == "pkg-aur" || action == "pkg-remove") {
        const char *command = action == "pkg-aur" ? "up-pkg-aur-install" : action == "pkg-remove" ? "up-pkg-remove"
                                                                                                  : "up-pkg-install";
        std::vector<std::string> argv = {"alacritty", "-e", command};
        if (!detail.empty())
            argv.push_back(detail);
        return spawn_request(std::move(argv));
    }
    if (action == "reload-i3")
        return spawn_request({"i3-msg", "reload"});
    if (action == "restart-i3")
        return spawn_request({"i3-msg", "restart"});
    if (action == "layout-toggle")
        return spawn_request({"up-layout-toggle"});
    if (action == "logout")
        return spawn_request({"up-session-action", "logout"});
    if (action == "suspend")
        return spawn_request({"systemctl", "suspend", "--no-ask-password"});
    if (action == "hibernate")
        return spawn_request({"systemctl", "hibernate", "--no-ask-password"});
    if (action == "reboot")
        return spawn_request({"up-session-action", "reboot"});
    if (action == "poweroff")
        return spawn_request({"up-session-action", "poweroff"});
    if (action == "update")
        return spawn_request({"alacritty", "-e", "sudo", "-E", "up-update"});
    if (action == "add-user")
        return spawn_request({"alacritty", "-e", "sudo", "up-add-user"});
    if (action == "set-power-profile") {
        if (!one_of(detail, "performance", "balanced", "power-saver"))
            return unbound_request();
        return spawn_request({"powerprofilesctl", "set", detail});
    }
    if (action == "set-lid") {
        if (!one_of(detail, "suspend", "lock", "ignore"))
            return unbound_request();
        if (config_up(home).empty())
            return unbound_request();
        return internal_request(action, detail);
    }
    if (action == "set-lock-theme") {
        if (detail != "ink" && detail != "paper" && detail != "pine" && detail != "night" && detail != "clock")
            return unbound_request();
        if (config_up(home).empty())
            return unbound_request();
        return internal_request(action, detail);
    }
    if (action == "lock-now") {
        if (!home.empty()) {
            const std::string helper = home + "/.local/bin/up-lock";
            if (access(helper.c_str(), X_OK) == 0)
                return spawn_request({helper, "now"});
        }
        return spawn_request({"i3lock", "--color=" + lock_color(lock_theme_name(home))});
    }
    if (action == "ai-log") {
        const auto plus = detail.rfind('+');
        if (plus == std::string::npos || plus == 0)
            return unbound_request();
        const std::string provider = detail.substr(0, plus);
        int tokens = 0;
        if (!provider_ok(provider) || !parse_count(detail.substr(plus + 1), &tokens))
            return unbound_request();
        if (state_up(home).empty())
            return unbound_request();
        return internal_request(action, detail);
    }
    if (action == "open-plugin") {
        if (detail != "menu" && !tool_page_name(detail))
            return unbound_request();
        return internal_request(action, detail);
    }
    if (action == "menu-close")
        return internal_request(action, detail);
    if (action == "pick-choose") {
        if (detail.empty())
            return unbound_request();
        return internal_request(action, detail);
    }
    if (action == "bar-move") {
        const auto plus = detail.rfind('+');
        if (plus == std::string::npos || plus == 0 || plus + 1 >= detail.size())
            return unbound_request();
        const std::string id = detail.substr(0, plus);
        const std::string direction = detail.substr(plus + 1);
        if (!bar_slot(id) || (direction != "left" && direction != "right") || config_root(home).empty())
            return unbound_request();
        return internal_request(action, detail);
    }
    return unknown_request();
}

bool commit_shell_write(const std::string &action, const std::string &detail, const std::string &home)
{
    if (action == "set-power-profile") {
        if (!one_of(detail, "performance", "balanced", "power-saver"))
            return false;
        return true;
    }
    if (action == "set-lid") {
        if (!one_of(detail, "suspend", "lock", "ignore"))
            return false;
        const std::string folder = config_up(home);
        if (folder.empty())
            return false;
        if (!apply_lid_choice(detail))
            return false;
        PowerSettings settings = load_power(home);
        settings.lid = detail;
        if (!save_power(home, settings))
            return false;
        const std::string dropin = "[Login]\nHandleLidSwitch=" + detail + "\n";
        return write_file(folder + "/power-lid.conf", dropin);
    }
    if (action == "set-lock-theme") {
        if (detail != "ink" && detail != "paper" && detail != "pine" && detail != "night" && detail != "clock")
            return false;
        const std::string folder = config_up(home);
        return !folder.empty() && write_file(folder + "/lock-theme", detail + "\n");
    }
    if (action == "ai-log") {
        const auto plus = detail.rfind('+');
        if (plus == std::string::npos || plus == 0)
            return false;
        const std::string provider = detail.substr(0, plus);
        int tokens = 0;
        if (!provider_ok(provider) || !parse_count(detail.substr(plus + 1), &tokens))
            return false;
        const std::string folder = state_up(home);
        if (folder.empty())
            return false;
        const std::string path = folder + "/ai-usage.json";
        std::vector<LedgerEntry> entries = load_ledger(path);
        if (entries.size() >= 400)
            entries.erase(entries.begin(), entries.begin() + static_cast<std::ptrdiff_t>(entries.size() - 399));
        LedgerEntry entry;
        entry.time = static_cast<long long>(std::time(nullptr));
        entry.provider = provider;
        entry.tokens = tokens;
        entries.push_back(entry);
        return save_ledger(path, entries);
    }
    if (action == "bar-move")
        return move_bar(home, detail);
    return true;
}
