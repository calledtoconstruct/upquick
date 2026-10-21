#pragma once

#include <cstdint>
#include <string>

// Free space only. The mount path is not a field.
struct DiskSpace {
    bool ok = false;
    std::uint64_t total = 0;
    std::uint64_t free = 0;
};

struct DiskSnapshot {
    std::uint64_t seq = 0;
    bool available = false;
    std::string reason;
    int free_percent = 0;
};

DiskSnapshot disk_from_space(const DiskSpace &space, std::uint64_t seq);
DiskSnapshot read_disk(std::uint64_t seq);
std::string disk_json(const DiskSnapshot &snapshot);
std::string disk_label(const DiskSnapshot &snapshot);
