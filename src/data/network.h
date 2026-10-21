#pragma once

#include <cstdint>
#include <string>

// Wireless link only. The interface name is not a field.
struct WirelessReading {
    bool up = false;
    bool signal_known = false;
    int signal = 0;
};

struct NetworkSnapshot {
    std::uint64_t seq = 0;
    bool available = false;
    std::string reason;
    bool up = false;
    bool signal_known = false;
    int signal = 0;
};

// Round quality / max_quality into 0..100. A non-positive max is 70.
int wireless_signal_percent(int quality, int max_quality);

NetworkSnapshot network_from_reading(const WirelessReading &reading, std::uint64_t seq);
NetworkSnapshot read_network(std::uint64_t seq);
std::string network_json(const NetworkSnapshot &snapshot);
std::string network_label(const NetworkSnapshot &snapshot);
bool network_label_urgent(const NetworkSnapshot &snapshot);
