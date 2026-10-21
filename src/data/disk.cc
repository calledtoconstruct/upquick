#include "data/disk.h"

#include "bar/icons.h"
#include "data/json.h"

#include <cstdint>
#include <string>

#include <sys/statvfs.h>

namespace {

DiskSnapshot disk_unavailable(std::uint64_t seq)
{
    DiskSnapshot snapshot;
    snapshot.seq = seq;
    snapshot.available = false;
    snapshot.reason = "unavailable";
    return snapshot;
}

} // namespace

DiskSnapshot disk_from_space(const DiskSpace &space, std::uint64_t seq)
{
    if (!space.ok || space.total == 0)
        return disk_unavailable(seq);
    std::uint64_t free = space.free;
    if (free > space.total)
        free = space.total;
    DiskSnapshot snapshot;
    snapshot.seq = seq;
    snapshot.available = true;
    snapshot.free_percent = static_cast<int>((free * 100) / space.total);
    return snapshot;
}

DiskSnapshot read_disk(std::uint64_t seq)
{
    struct statvfs st {};
    // The root mount is an argument to statvfs, not a snapshot field.
    if (statvfs("/", &st) != 0 || st.f_frsize == 0)
        return disk_from_space(DiskSpace{}, seq);
    if (st.f_blocks > static_cast<std::uint64_t>(-1) / st.f_frsize)
        return disk_from_space(DiskSpace{}, seq);
    if (st.f_bavail > static_cast<std::uint64_t>(-1) / st.f_frsize)
        return disk_from_space(DiskSpace{}, seq);
    DiskSpace space;
    space.ok = true;
    space.total = static_cast<std::uint64_t>(st.f_blocks) * static_cast<std::uint64_t>(st.f_frsize);
    space.free = static_cast<std::uint64_t>(st.f_bavail) * static_cast<std::uint64_t>(st.f_frsize);
    return disk_from_space(space, seq);
}

std::string disk_json(const DiskSnapshot &snapshot)
{
    if (!snapshot.available)
        return json_unavailable("disk", snapshot.seq, snapshot.reason.c_str());
    JsonWriter writer;
    writer.begin_object();
    writer.key("source");
    writer.string("disk");
    writer.key("seq");
    writer.integer(static_cast<long long>(snapshot.seq));
    writer.key("available");
    writer.boolean(true);
    writer.key("freePercent");
    writer.integer(snapshot.free_percent);
    writer.end_object();
    return writer.str();
}

std::string disk_label(const DiskSnapshot &snapshot)
{
    if (!snapshot.available)
        return kLabelUnavailable;
    return std::to_string(snapshot.free_percent) + "%";
}
