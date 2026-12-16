#pragma once

#include <cstdint>
#include <string>

// Fake or real sink level. No sink name.
struct VolumeSink {
    bool present = false;
    int percent = 0;
    bool muted = false;
};

struct VolumeSnapshot {
    std::uint64_t seq = 0;
    bool available = false;
    std::string reason;
    int percent = 0;
    bool muted = false;
};

// Pulse norm is 65536. Round so a percent survives a write and a read.
unsigned percent_to_pa(int percent);
int pa_to_percent(unsigned pa);

void volume_change(VolumeSink *sink, int delta);
void volume_set(VolumeSink *sink, int percent);
void volume_toggle_mute(VolumeSink *sink);
VolumeSnapshot volume_snapshot(const VolumeSink &sink, std::uint64_t seq);
VolumeSnapshot volume_pending(std::uint64_t seq);
std::string volume_json(const VolumeSnapshot &snapshot);
std::string volume_label(const VolumeSnapshot &snapshot);
bool volume_label_urgent(const VolumeSnapshot &snapshot);
