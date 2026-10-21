#include "data/battery.h"

#include "bar/icons.h"
#include "data/json.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

#include <dirent.h>

namespace {

int clamp_percent(int percent)
{
    if (percent < 0)
        return 0;
    if (percent > 100)
        return 100;
    return percent;
}

const char *state_name(BatteryState state)
{
    if (state == BatteryState::Charging)
        return "charging";
    if (state == BatteryState::Discharging)
        return "discharging";
    if (state == BatteryState::Full)
        return "full";
    return "unknown";
}

BatteryState state_from_sysfs(const std::string &status)
{
    if (status == "Charging")
        return BatteryState::Charging;
    if (status == "Discharging")
        return BatteryState::Discharging;
    if (status == "Full")
        return BatteryState::Full;
    return BatteryState::Unknown;
}

std::string read_trimmed(const std::string &path)
{
    std::ifstream in(path);
    if (!in)
        return {};
    std::string text;
    std::getline(in, text);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' '))
        text.pop_back();
    return text;
}

bool parse_capacity(const std::string &text, int *percent)
{
    if (text.empty() || percent == nullptr)
        return false;
    char *end = nullptr;
    const long value = std::strtol(text.c_str(), &end, 10);
    if (end == text.c_str() || *end != '\0')
        return false;
    *percent = clamp_percent(static_cast<int>(value));
    return true;
}

} // namespace

BatterySnapshot battery_from_reading(const BatteryReading &reading, std::uint64_t seq)
{
    if (!reading.present)
        return battery_missing(seq);
    BatterySnapshot snapshot;
    snapshot.seq = seq;
    snapshot.available = true;
    snapshot.percent = clamp_percent(reading.percent);
    snapshot.state = state_name(reading.state);
    snapshot.charging = reading.state == BatteryState::Charging;
    snapshot.low = reading.state == BatteryState::Discharging && snapshot.percent <= 15;
    return snapshot;
}

BatterySnapshot battery_missing(std::uint64_t seq)
{
    BatterySnapshot snapshot;
    snapshot.seq = seq;
    snapshot.available = false;
    snapshot.reason = "missing";
    return snapshot;
}

BatterySnapshot read_battery(std::uint64_t seq)
{
    DIR *dir = opendir("/sys/class/power_supply");
    if (dir == nullptr)
        return battery_missing(seq);
    BatterySnapshot snapshot = battery_missing(seq);
    while (const dirent *entry = readdir(dir)) {
        if (entry->d_name[0] == '\0' || entry->d_name[0] == '.')
            continue;
        const std::string name = entry->d_name;
        if (name.find('/') != std::string::npos)
            continue;
        const std::string base = "/sys/class/power_supply/" + name;
        if (read_trimmed(base + "/type") != "Battery")
            continue;
        int percent = 0;
        if (!parse_capacity(read_trimmed(base + "/capacity"), &percent))
            continue;
        BatteryReading reading;
        reading.present = true;
        reading.percent = percent;
        reading.state = state_from_sysfs(read_trimmed(base + "/status"));
        snapshot = battery_from_reading(reading, seq);
        break;
    }
    closedir(dir);
    return snapshot;
}

std::string battery_json(const BatterySnapshot &snapshot)
{
    if (!snapshot.available)
        return json_unavailable("battery", snapshot.seq,
                                snapshot.reason.empty() ? "missing" : snapshot.reason.c_str());
    JsonWriter writer;
    writer.begin_object();
    writer.key("source");
    writer.string("battery");
    writer.key("seq");
    writer.integer(static_cast<long long>(snapshot.seq));
    writer.key("available");
    writer.boolean(true);
    writer.key("percent");
    writer.integer(snapshot.percent);
    writer.key("charging");
    writer.boolean(snapshot.charging);
    writer.key("state");
    writer.string(snapshot.state);
    writer.key("low");
    writer.boolean(snapshot.low);
    writer.end_object();
    return writer.str();
}

std::string battery_label(const BatterySnapshot &snapshot)
{
    if (!snapshot.available)
        return kLabelUnavailable;
    const int percent = snapshot.percent;
    if (battery_label_urgent(snapshot))
        return "! " + std::to_string(percent) + "%";
    return std::to_string(percent) + "%";
}

bool battery_label_urgent(const BatterySnapshot &snapshot)
{
    return snapshot.available && snapshot.low;
}
