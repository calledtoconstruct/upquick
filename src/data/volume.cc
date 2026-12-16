#include "data/volume.h"

#include "bar/icons.h"
#include "data/json.h"

#include <string>

namespace {

int clamp_percent(int percent)
{
    if (percent < 0)
        return 0;
    if (percent > 100)
        return 100;
    return percent;
}

} // namespace

unsigned percent_to_pa(int percent)
{
    const int clamped = clamp_percent(percent);
    return static_cast<unsigned>((clamped * 65536 + 50) / 100);
}

int pa_to_percent(unsigned pa)
{
    if (pa > 65536u)
        pa = 65536u;
    return static_cast<int>((pa * 100u + 32768u) / 65536u);
}

void volume_change(VolumeSink *sink, int delta)
{
    if (sink == nullptr || !sink->present)
        return;
    sink->percent = clamp_percent(sink->percent + delta);
}

void volume_set(VolumeSink *sink, int percent)
{
    if (sink == nullptr || !sink->present)
        return;
    sink->percent = clamp_percent(percent);
}

void volume_toggle_mute(VolumeSink *sink)
{
    if (sink == nullptr || !sink->present)
        return;
    sink->muted = !sink->muted;
}

VolumeSnapshot volume_snapshot(const VolumeSink &sink, std::uint64_t seq)
{
    VolumeSnapshot snapshot;
    snapshot.seq = seq;
    if (!sink.present) {
        snapshot.available = false;
        snapshot.reason = "unavailable";
        return snapshot;
    }
    snapshot.available = true;
    snapshot.percent = clamp_percent(sink.percent);
    snapshot.muted = sink.muted;
    return snapshot;
}

VolumeSnapshot volume_pending(std::uint64_t seq)
{
    VolumeSnapshot snapshot;
    snapshot.seq = seq;
    snapshot.available = false;
    snapshot.reason = "pending";
    return snapshot;
}

std::string volume_json(const VolumeSnapshot &snapshot)
{
    if (!snapshot.available)
        return json_unavailable("volume", snapshot.seq,
                                snapshot.reason.empty() ? "unavailable" : snapshot.reason.c_str());
    JsonWriter writer;
    writer.begin_object();
    writer.key("source");
    writer.string("volume");
    writer.key("seq");
    writer.integer(static_cast<long long>(snapshot.seq));
    writer.key("available");
    writer.boolean(true);
    writer.key("percent");
    writer.integer(snapshot.percent);
    writer.key("muted");
    writer.boolean(snapshot.muted);
    writer.end_object();
    return writer.str();
}

std::string volume_label(const VolumeSnapshot &snapshot)
{
    if (!snapshot.available)
        return kLabelUnavailable;
    if (snapshot.muted)
        return "Muted";
    return std::to_string(snapshot.percent) + "%";
}

bool volume_label_urgent(const VolumeSnapshot &snapshot)
{
    return snapshot.available && snapshot.muted;
}
