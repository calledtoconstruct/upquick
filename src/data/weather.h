#pragma once

#include "data/time.h"

#include <cstdint>
#include <string>
#include <vector>

// One forecast day. label is shell text, not a string from the response.
struct WeatherDay {
    std::string label;
    int high_c = 0;
    int low_c = 0;
    std::string condition;
};

// No latitude, longitude, URL, or raw WMO code.
struct WeatherSnapshot {
    std::uint64_t seq = 0;
    bool available = false;
    std::string reason;
    std::string place;
    std::string condition;
    int temp_c = 0;
    std::string text;
    std::vector<WeatherDay> days;
};

bool weather_coordinates_ok(double latitude, double longitude);

// Empty unless both coordinates are finite and in range.
// The result is the only URL the client may request.
std::string weather_forecast_url(double latitude, double longitude);
bool weather_url_allowed(const std::string &url);

WeatherSnapshot weather_pending(std::uint64_t seq);
WeatherSnapshot weather_unavailable(std::uint64_t seq);

// Parses one Open-Meteo forecast body. A body over 64 KiB is not parsed.
// today supplies the day labels. The body is not copied into the snapshot.
WeatherSnapshot weather_from_body(const std::string &body,
                                  const std::string &place,
                                  const CivilTime &today,
                                  std::uint64_t seq);

std::string weather_json(const WeatherSnapshot &snapshot);
