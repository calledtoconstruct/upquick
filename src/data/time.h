#pragma once

#include <cstdint>
#include <string>

// Local civil time. A calendar must use these fields and not interpret epoch_ms.
struct CivilTime {
    int year = 1970;
    int month = 1;
    int day = 1;
    int hour = 0;
    int minute = 0;
    int second = 0;
    std::int64_t epoch_ms = 0;
};

struct TimeSnapshot {
    std::uint64_t seq = 0;
    bool available = false;
    std::string reason;
    std::int64_t epoch_ms = 0;
    std::string text;
    std::string iso;
    int year = 0;
    int month = 0;
    int day = 0;
    int hour = 0;
    int minute = 0;
};

TimeSnapshot time_from_civil(const CivilTime &civil, std::uint64_t seq);
TimeSnapshot time_now(std::uint64_t seq);
std::string time_json(const TimeSnapshot &snapshot);

// Bar date label. YYYY-MM-DD HH:MM, or the unavailable mark.
std::string date_label(const TimeSnapshot &snapshot);
