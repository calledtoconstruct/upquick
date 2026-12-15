#pragma once

#include "data/time.h"
#include "loader/loader.h"

#include <cstdint>
#include <string>
#include <vector>

// One civil clock. No zoneinfo path and no epoch.
struct ZoneReading {
    std::string label;
    int hour = 0;
    int minute = 0;
    std::string text;
    int day_offset = 0;
};

struct ZonesSnapshot {
    std::uint64_t seq = 0;
    bool available = false;
    std::string reason;
    std::vector<ZoneReading> zones;
};

std::vector<ZoneName> default_zones();
ZonesSnapshot zones_pending(std::uint64_t seq);

// Converts accepted names at local.epoch_ms. Does not call tzset and does not
// change the process timezone. Rejected names are dropped. available is true
// once the conversion has run, including when every name was dropped.
ZonesSnapshot zones_at(const std::vector<ZoneName> &wanted, const CivilTime &local, std::uint64_t seq);

std::string zones_json(const ZonesSnapshot &snapshot);
