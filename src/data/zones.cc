#include "data/zones.h"

#include "data/json.h"

#include <QDate>
#include <QDateTime>
#include <QTimeZone>

#include <cstdio>

namespace {

ZoneReading reading_at(const ZoneName &name, const CivilTime &local)
{
    ZoneReading reading;
    if (!tz_name_ok(name.tz))
        return reading;
    const QByteArray id(name.tz.data(), static_cast<int>(name.tz.size()));
    const QTimeZone zone(id);
    if (!zone.isValid())
        return reading;
    const QDateTime when = QDateTime::fromSecsSinceEpoch(local.epoch_ms / 1000, zone);
    const QDate local_date(local.year, local.month, local.day);
    if (!when.isValid() || !local_date.isValid())
        return reading;
    const int hour = when.time().hour();
    const int minute = when.time().minute();
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59)
        return reading;
    int delta = static_cast<int>(local_date.daysTo(when.date()));
    if (delta > 1)
        delta = 1;
    if (delta < -1)
        delta = -1;
    char text[8];
    std::snprintf(text, sizeof text, "%02d:%02d", hour, minute);
    reading.label = name.label;
    reading.hour = hour;
    reading.minute = minute;
    reading.text = text;
    reading.day_offset = delta;
    return reading;
}

bool filled(const ZoneReading &reading)
{
    return !reading.text.empty();
}

} // namespace

std::vector<ZoneName> default_zones()
{
    return {
        ZoneName{"UTC", "UTC"},
        ZoneName{"New York", "America/New_York"},
        ZoneName{"Tokyo", "Asia/Tokyo"},
    };
}

ZonesSnapshot zones_pending(std::uint64_t seq)
{
    ZonesSnapshot snapshot;
    snapshot.seq = seq;
    snapshot.reason = "pending";
    return snapshot;
}

ZonesSnapshot zones_at(const std::vector<ZoneName> &wanted, const CivilTime &local, std::uint64_t seq)
{
    ZonesSnapshot snapshot;
    snapshot.seq = seq;
    snapshot.available = true;
    std::size_t kept = 0;
    for (const ZoneName &name : wanted) {
        if (kept >= 6)
            break;
        const ZoneReading reading = reading_at(name, local);
        if (!filled(reading))
            continue;
        snapshot.zones.push_back(reading);
        ++kept;
    }
    return snapshot;
}

std::string zones_json(const ZonesSnapshot &snapshot)
{
    if (!snapshot.available)
        return json_unavailable("zones", snapshot.seq,
                                snapshot.reason.empty() ? "pending" : snapshot.reason.c_str());
    JsonWriter writer;
    writer.begin_object();
    writer.key("source");
    writer.string("zones");
    writer.key("seq");
    writer.integer(static_cast<long long>(snapshot.seq));
    writer.key("available");
    writer.boolean(true);
    writer.key("zones");
    writer.begin_array();
    for (const ZoneReading &zone : snapshot.zones) {
        writer.begin_object();
        writer.key("label");
        writer.string(zone.label);
        writer.key("hour");
        writer.integer(zone.hour);
        writer.key("minute");
        writer.integer(zone.minute);
        writer.key("text");
        writer.string(zone.text);
        writer.key("dayOffset");
        writer.integer(zone.day_offset);
        writer.end_object();
    }
    writer.end_array();
    writer.end_object();
    return writer.str();
}
