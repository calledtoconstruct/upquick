#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "data/weather.h"
#include "data/zones.h"
#include "loader/loader.h"

#include <QCoreApplication>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

namespace {

int g_failures = 0;

void expect(bool condition, const char *text, int line)
{
    if (condition)
        return;
    std::fprintf(stderr, "fail pack_test.cc:%d: %s\n", line, text);
    ++g_failures;
}

void expect_str(const std::string &actual, const std::string &wanted, const char *text, int line)
{
    if (actual == wanted)
        return;
    std::fprintf(stderr, "fail pack_test.cc:%d: %s actual=\"%s\" wanted=\"%s\"\n", line, text,
                 actual.c_str(), wanted.c_str());
    ++g_failures;
}

void expect_int(int actual, int wanted, const char *text, int line)
{
    if (actual == wanted)
        return;
    std::fprintf(stderr, "fail pack_test.cc:%d: %s actual=%d wanted=%d\n", line, text, actual, wanted);
    ++g_failures;
}

const char *kBody =
    "{"
    "\"latitude\":40.5,"
    "\"current\":{\"temperature_2m\":18.4,\"weather_code\":0,\"time\":\"2026-01-15T03:00\"},"
    "\"daily\":{"
    "\"weather_code\":[0,2,95],"
    "\"temperature_2m_max\":[20.2,19,15],"
    "\"temperature_2m_min\":[10,9.6,8]"
    "}"
    "}";

void test_coordinates()
{
    expect(weather_coordinates_ok(90, 180), "edges are in range", __LINE__);
    expect(weather_coordinates_ok(-90, -180), "negative edges are in range", __LINE__);
    expect(!weather_coordinates_ok(90.1, 0), "latitude past 90 is rejected", __LINE__);
    expect(!weather_coordinates_ok(0, 180.1), "longitude past 180 is rejected", __LINE__);
    expect(!weather_coordinates_ok(std::nan(""), 0), "nan latitude is rejected", __LINE__);
    const std::string url = weather_forecast_url(40.5, -73.25);
    expect(weather_url_allowed(url), "forecast url is the one host", __LINE__);
    expect(url.find("latitude=40.500000") != std::string::npos, "latitude is formatted from the number", __LINE__);
    expect(url.find("longitude=-73.250000") != std::string::npos, "longitude is formatted from the number", __LINE__);
    expect(url.find("api.open-meteo.com") != std::string::npos, "host is open-meteo", __LINE__);
    expect(weather_forecast_url(90.1, 0).empty(), "an out of range coordinate builds no url", __LINE__);
    expect(!weather_url_allowed("https://api.open-meteo.com.evil/v1/forecast?x=1"), "a lookalike host is rejected", __LINE__);
    expect(!weather_url_allowed("https://user@api.open-meteo.com/v1/forecast?x=1"), "userinfo is rejected", __LINE__);
}

void test_body()
{
    CivilTime today;
    today.year = 1970;
    today.month = 1;
    today.day = 1;
    const WeatherSnapshot snapshot = weather_from_body(kBody, "Town", today, 4);
    expect(snapshot.available, "expected body is available", __LINE__);
    expect_int(snapshot.temp_c, 18, "temperature rounds to an integer", __LINE__);
    expect_str(snapshot.condition, "clear", "code 0 is clear", __LINE__);
    expect_str(snapshot.text, "18\xC2\xB0" "C", "text is the integer with a degree sign", __LINE__);
    expect_str(snapshot.place, "Town", "place is the configured string", __LINE__);
    expect_int(static_cast<int>(snapshot.days.size()), 3, "three forecast days", __LINE__);
    if (snapshot.days.size() == 3) {
        expect_str(snapshot.days[0].label, "Today", "first day is Today", __LINE__);
        expect_str(snapshot.days[1].label, "Fri", "1970-01-02 is Friday", __LINE__);
        expect_str(snapshot.days[2].label, "Sat", "1970-01-03 is Saturday", __LINE__);
        expect_str(snapshot.days[0].condition, "clear", "day code 0", __LINE__);
        expect_str(snapshot.days[1].condition, "cloudy", "day code 2", __LINE__);
        expect_str(snapshot.days[2].condition, "storm", "day code 95", __LINE__);
        expect_int(snapshot.days[0].high_c, 20, "high rounds", __LINE__);
        expect_int(snapshot.days[1].low_c, 10, "low rounds", __LINE__);
    }
    const std::string json = weather_json(snapshot);
    expect(json.find("latitude") == std::string::npos, "snapshot json has no latitude", __LINE__);
    expect(json.find("http") == std::string::npos, "snapshot json has no url", __LINE__);
    expect(json.find("weather_code") == std::string::npos, "snapshot json has no raw code", __LINE__);
    expect(!weather_from_body("{}", "Town", today, 1).available, "a body without the forecast shape is unavailable", __LINE__);
    expect(!weather_from_body(std::string(65537, '{'), "Town", today, 1).available, "an oversized body is not parsed", __LINE__);
    expect_str(weather_json(weather_pending(2)),
               "{\"source\":\"weather\",\"seq\":2,\"available\":false,\"reason\":\"pending\"}",
               "pending weather", __LINE__);
}

void test_zones()
{
    expect(tz_name_ok("UTC"), "UTC is a zone name", __LINE__);
    expect(tz_name_ok("America/New_York"), "a slash name is a zone name", __LINE__);
    expect(tz_name_ok("Etc/GMT+5"), "a digit after a slash stays eligible", __LINE__);
    expect(!tz_name_ok("EST5EDT"), "a POSIX rule is rejected", __LINE__);
    expect(!tz_name_ok("America/../../.ssh/id_rsa"), "dot segments are rejected", __LINE__);
    expect(!tz_name_ok("/etc/passwd"), "an absolute path is rejected", __LINE__);

    std::tm civil{};
    civil.tm_year = 2026 - 1900;
    civil.tm_mon = 0;
    civil.tm_mday = 15;
    civil.tm_hour = 3;
    civil.tm_min = 30;
    civil.tm_sec = 0;
    const std::time_t seconds = timegm(&civil);
    expect(seconds > 0, "timegm", __LINE__);

    CivilTime local;
    local.year = 2026;
    local.month = 1;
    local.day = 15;
    local.hour = 3;
    local.minute = 30;
    local.epoch_ms = static_cast<std::int64_t>(seconds) * 1000;

    const ZonesSnapshot dropped = zones_at({ZoneName{"East", "EST5EDT"}}, local, 1);
    expect(dropped.available, "a rejected name still finishes the conversion", __LINE__);
    expect(dropped.zones.empty(), "EST5EDT is dropped", __LINE__);

    const ZonesSnapshot clocks = zones_at(default_zones(), local, 3);
    expect_int(static_cast<int>(clocks.zones.size()), 3, "three default clocks", __LINE__);
    if (clocks.zones.size() == 3) {
        expect_str(clocks.zones[0].label, "UTC", "utc label", __LINE__);
        expect_str(clocks.zones[0].text, "03:30", "utc clock", __LINE__);
        expect_int(clocks.zones[0].day_offset, 0, "utc day", __LINE__);
        expect_str(clocks.zones[1].text, "22:30", "new york is five hours behind in January", __LINE__);
        expect_int(clocks.zones[1].day_offset, -1, "new york is still the previous date", __LINE__);
        expect_str(clocks.zones[2].text, "12:30", "tokyo is nine hours ahead", __LINE__);
        expect_int(clocks.zones[2].day_offset, 0, "tokyo is the same date", __LINE__);
    }
    const std::string json = zones_json(clocks);
    expect(json.find("America/") == std::string::npos, "zone json has no path", __LINE__);
    expect(json.find("epoch") == std::string::npos, "zone json has no epoch", __LINE__);
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    test_coordinates();
    test_body();
    test_zones();
    if (g_failures != 0) {
        std::fprintf(stderr, "pack_test: %d failed\n", g_failures);
        return 1;
    }
    std::printf("pack_test: ok\n");
    return 0;
}
