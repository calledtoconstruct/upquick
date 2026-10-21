#include "data/time.h"

#include "bar/icons.h"
#include "data/json.h"

#include <cstdio>
#include <ctime>

TimeSnapshot time_from_civil(const CivilTime &civil, std::uint64_t seq)
{
    TimeSnapshot snapshot;
    snapshot.seq = seq;
    snapshot.available = true;
    snapshot.epoch_ms = civil.epoch_ms;
    snapshot.year = civil.year;
    snapshot.month = civil.month;
    snapshot.day = civil.day;
    snapshot.hour = civil.hour;
    snapshot.minute = civil.minute;
    char text[32];
    std::snprintf(text, sizeof text, "%04d-%02d-%02d %02d:%02d", civil.year, civil.month, civil.day,
                  civil.hour, civil.minute);
    char iso[32];
    std::snprintf(iso, sizeof iso, "%04d-%02d-%02dT%02d:%02d:%02d", civil.year, civil.month, civil.day,
                  civil.hour, civil.minute, civil.second);
    snapshot.text = text;
    snapshot.iso = iso;
    return snapshot;
}

TimeSnapshot time_now(std::uint64_t seq)
{
    timespec ts{};
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0)
        return time_from_civil(CivilTime{}, seq);
    std::tm local{};
    const std::time_t seconds = ts.tv_sec;
    if (localtime_r(&seconds, &local) == nullptr)
        return time_from_civil(CivilTime{}, seq);
    CivilTime civil;
    civil.year = local.tm_year + 1900;
    civil.month = local.tm_mon + 1;
    civil.day = local.tm_mday;
    civil.hour = local.tm_hour;
    civil.minute = local.tm_min;
    civil.second = local.tm_sec;
    civil.epoch_ms = static_cast<std::int64_t>(ts.tv_sec) * 1000
        + static_cast<std::int64_t>(ts.tv_nsec / 1000000);
    return time_from_civil(civil, seq);
}

std::string time_json(const TimeSnapshot &snapshot)
{
    if (!snapshot.available)
        return json_unavailable("time", snapshot.seq, snapshot.reason.c_str());
    JsonWriter writer;
    writer.begin_object();
    writer.key("source");
    writer.string("time");
    writer.key("seq");
    writer.integer(static_cast<long long>(snapshot.seq));
    writer.key("available");
    writer.boolean(true);
    writer.key("epochMs");
    writer.integer(snapshot.epoch_ms);
    writer.key("text");
    writer.string(snapshot.text);
    writer.key("iso");
    writer.string(snapshot.iso);
    writer.key("year");
    writer.integer(snapshot.year);
    writer.key("month");
    writer.integer(snapshot.month);
    writer.key("day");
    writer.integer(snapshot.day);
    writer.key("hour");
    writer.integer(snapshot.hour);
    writer.key("minute");
    writer.integer(snapshot.minute);
    writer.end_object();
    return writer.str();
}

std::string date_label(const TimeSnapshot &snapshot)
{
    if (!snapshot.available || snapshot.text.empty())
        return kLabelUnavailable;
    return snapshot.text;
}
