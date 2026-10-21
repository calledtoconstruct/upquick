#pragma once

#include <cstdint>
#include <string>

enum class BatteryState { Charging, Discharging, Full, Unknown };

// No power-supply name and no sysfs path. The reader keeps those local.
struct BatteryReading {
    bool present = false;
    int percent = 0;
    BatteryState state = BatteryState::Unknown;
};

struct BatterySnapshot {
    std::uint64_t seq = 0;
    bool available = false;
    std::string reason;
    int percent = 0;
    bool charging = false;
    std::string state;
    bool low = false;
};

BatterySnapshot battery_from_reading(const BatteryReading &reading, std::uint64_t seq);
BatterySnapshot battery_missing(std::uint64_t seq);
BatterySnapshot read_battery(std::uint64_t seq);
std::string battery_json(const BatterySnapshot &snapshot);
std::string battery_label(const BatterySnapshot &snapshot);
bool battery_label_urgent(const BatterySnapshot &snapshot);
