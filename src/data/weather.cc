#include "data/weather.h"

#include "data/json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {

constexpr std::size_t kBodyCap = 65536;
constexpr const char *kForecastPrefix = "https://api.open-meteo.com/v1/forecast?";

const char *kWeekdays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};

bool finite_coord(double value, double low, double high)
{
    return std::isfinite(value) && value >= low && value <= high;
}

std::string format_coord(double value)
{
    const double mag = std::fabs(value);
    const long long micro = std::llround(mag * 1000000.0);
    if (micro == 0)
        return "0.000000";
    const long long whole = micro / 1000000;
    const long long frac = micro % 1000000;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%s%lld.%06lld", value < 0 ? "-" : "", whole, frac);
    return buf;
}

int days_from_civil(int year, unsigned month, unsigned day)
{
    year -= month <= 2;
    const int era = (year >= 0 ? year : year - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(year - era * 400);
    const unsigned doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<int>(doe) - 719468;
}

void civil_from_days(int z, int *year, int *month, int *day)
{
    z += 719468;
    const int era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int y = static_cast<int>(yoe) + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp < 10 ? mp + 3 : mp - 9;
    y += (m <= 2);
    if (year != nullptr)
        *year = y;
    if (month != nullptr)
        *month = static_cast<int>(m);
    if (day != nullptr)
        *day = static_cast<int>(d);
}

int weekday_index(int year, int month, int day)
{
    int index = (days_from_civil(year, static_cast<unsigned>(month), static_cast<unsigned>(day)) + 4) % 7;
    if (index < 0)
        index += 7;
    return index;
}

const char *wmo_condition(int code)
{
    if (code == 0)
        return "clear";
    if (code >= 1 && code <= 3)
        return "cloudy";
    if (code == 45 || code == 48)
        return "fog";
    if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82))
        return "rain";
    if ((code >= 71 && code <= 77) || code == 85 || code == 86)
        return "snow";
    if (code >= 95 && code <= 99)
        return "storm";
    return "unknown";
}

bool whole_number(const JsonValue *value, int *out)
{
    if (value == nullptr || out == nullptr || value->type != JsonValue::Type::Number)
        return false;
    if (!std::isfinite(value->number))
        return false;
    const double rounded = std::round(value->number);
    if (std::fabs(value->number - rounded) > 1e-6)
        return false;
    if (rounded > 1000000.0 || rounded < -1000000.0)
        return false;
    *out = static_cast<int>(rounded);
    return true;
}

bool rounded_number(const JsonValue *value, int *out)
{
    if (value == nullptr || out == nullptr || value->type != JsonValue::Type::Number)
        return false;
    if (!std::isfinite(value->number))
        return false;
    const double rounded = std::round(value->number);
    if (rounded > 1000000.0 || rounded < -1000000.0)
        return false;
    *out = static_cast<int>(rounded);
    return true;
}

bool temp_text(int temp, std::string *text)
{
    char buf[32];
    const int wrote = std::snprintf(buf, sizeof buf, "%d\xC2\xB0" "C", temp);
    if (wrote <= 0 || wrote > 16 || text == nullptr)
        return false;
    *text = buf;
    return true;
}

const JsonValue *array_at(const JsonValue &value, std::size_t index)
{
    if (value.type != JsonValue::Type::Array || index >= value.array.size())
        return nullptr;
    return &value.array[index];
}

std::string day_label(const CivilTime &today, int offset)
{
    if (offset == 0)
        return "Today";
    int year = 0;
    int month = 0;
    int day = 0;
    const int base = days_from_civil(today.year, static_cast<unsigned>(today.month),
                                     static_cast<unsigned>(today.day));
    civil_from_days(base + offset, &year, &month, &day);
    return kWeekdays[weekday_index(year, month, day)];
}

} // namespace

bool weather_coordinates_ok(double latitude, double longitude)
{
    return finite_coord(latitude, -90.0, 90.0) && finite_coord(longitude, -180.0, 180.0);
}

std::string weather_forecast_url(double latitude, double longitude)
{
    if (!weather_coordinates_ok(latitude, longitude))
        return {};
    const std::string url = std::string(kForecastPrefix) + "latitude=" + format_coord(latitude)
        + "&longitude=" + format_coord(longitude)
        + "&current=temperature_2m,weather_code"
        + "&daily=weather_code,temperature_2m_max,temperature_2m_min"
        + "&forecast_days=3&timezone=auto";
    if (!weather_url_allowed(url))
        return {};
    return url;
}

bool weather_url_allowed(const std::string &url)
{
    const std::string prefix = kForecastPrefix;
    if (url.compare(0, prefix.size(), prefix) != 0)
        return false;
    if (url.find('@') != std::string::npos)
        return false;
    if (url.find("://", prefix.size()) != std::string::npos)
        return false;
    return true;
}

WeatherSnapshot weather_pending(std::uint64_t seq)
{
    WeatherSnapshot snapshot;
    snapshot.seq = seq;
    snapshot.reason = "pending";
    return snapshot;
}

WeatherSnapshot weather_unavailable(std::uint64_t seq)
{
    WeatherSnapshot snapshot;
    snapshot.seq = seq;
    snapshot.reason = "unavailable";
    return snapshot;
}

WeatherSnapshot weather_from_body(const std::string &body,
                                  const std::string &place,
                                  const CivilTime &today,
                                  std::uint64_t seq)
{
    if (body.size() > kBodyCap)
        return weather_unavailable(seq);
    JsonValue root;
    if (!json_parse(body, &root) || root.type != JsonValue::Type::Object)
        return weather_unavailable(seq);
    const JsonValue *current = root.find("current");
    const JsonValue *daily = root.find("daily");
    if (current == nullptr || daily == nullptr || current->type != JsonValue::Type::Object
        || daily->type != JsonValue::Type::Object)
        return weather_unavailable(seq);

    int temp = 0;
    int code = 0;
    if (!rounded_number(current->find("temperature_2m"), &temp) || !whole_number(current->find("weather_code"), &code))
        return weather_unavailable(seq);

    const JsonValue *codes = daily->find("weather_code");
    const JsonValue *highs = daily->find("temperature_2m_max");
    const JsonValue *lows = daily->find("temperature_2m_min");
    if (codes == nullptr || highs == nullptr || lows == nullptr)
        return weather_unavailable(seq);
    if (codes->type != JsonValue::Type::Array || highs->type != JsonValue::Type::Array
        || lows->type != JsonValue::Type::Array)
        return weather_unavailable(seq);
    if (codes->array.size() != 3 || highs->array.size() != 3 || lows->array.size() != 3)
        return weather_unavailable(seq);

    std::string text;
    if (!temp_text(temp, &text))
        return weather_unavailable(seq);

    WeatherSnapshot snapshot;
    snapshot.seq = seq;
    snapshot.available = true;
    snapshot.place = place;
    snapshot.condition = wmo_condition(code);
    snapshot.temp_c = temp;
    snapshot.text = text;
    snapshot.days.reserve(3);
    for (int index = 0; index < 3; ++index) {
        int day_code = 0;
        int high = 0;
        int low = 0;
        if (!whole_number(array_at(*codes, static_cast<std::size_t>(index)), &day_code)
            || !rounded_number(array_at(*highs, static_cast<std::size_t>(index)), &high)
            || !rounded_number(array_at(*lows, static_cast<std::size_t>(index)), &low))
            return weather_unavailable(seq);
        WeatherDay day;
        day.label = day_label(today, index);
        day.high_c = high;
        day.low_c = low;
        day.condition = wmo_condition(day_code);
        snapshot.days.push_back(std::move(day));
    }
    return snapshot;
}

std::string weather_json(const WeatherSnapshot &snapshot)
{
    if (!snapshot.available)
        return json_unavailable("weather", snapshot.seq,
                                snapshot.reason.empty() ? "unavailable" : snapshot.reason.c_str());
    JsonWriter writer;
    writer.begin_object();
    writer.key("source");
    writer.string("weather");
    writer.key("seq");
    writer.integer(static_cast<long long>(snapshot.seq));
    writer.key("available");
    writer.boolean(true);
    writer.key("place");
    writer.string(snapshot.place);
    writer.key("condition");
    writer.string(snapshot.condition);
    writer.key("tempC");
    writer.integer(snapshot.temp_c);
    writer.key("text");
    writer.string(snapshot.text);
    writer.key("days");
    writer.begin_array();
    for (const WeatherDay &day : snapshot.days) {
        writer.begin_object();
        writer.key("label");
        writer.string(day.label);
        writer.key("highC");
        writer.integer(day.high_c);
        writer.key("lowC");
        writer.integer(day.low_c);
        writer.key("condition");
        writer.string(day.condition);
        writer.end_object();
    }
    writer.end_array();
    writer.end_object();
    return writer.str();
}
