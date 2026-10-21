#include "data/memory.h"

#include "bar/icons.h"
#include "data/json.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

namespace {

std::uint64_t parse_kib(const std::string &line)
{
    const std::size_t colon = line.find(':');
    if (colon == std::string::npos)
        return 0;
    const char *start = line.c_str() + colon + 1;
    char *end = nullptr;
    const unsigned long long value = std::strtoull(start, &end, 10);
    if (end == start)
        return 0;
    return static_cast<std::uint64_t>(value);
}

} // namespace

std::string memory_used_text(std::uint64_t used_kib)
{
    constexpr std::uint64_t kMib = 1024ull;
    constexpr std::uint64_t kGib = 1024ull * 1024ull;
    // Integer digits so the label does not follow the process locale.
    if (used_kib < kGib) {
        const std::uint64_t mib = (used_kib + kMib / 2) / kMib;
        return std::to_string(mib) + " MiB";
    }
    const std::uint64_t hundredths = (used_kib * 100ull + kGib / 2) / kGib;
    const std::uint64_t whole = hundredths / 100ull;
    const unsigned frac = static_cast<unsigned>(hundredths % 100ull);
    char buf[64];
    std::snprintf(buf, sizeof buf, "%llu.%02u GiB", static_cast<unsigned long long>(whole), frac);
    return buf;
}

MemorySnapshot memory_from_kib(std::uint64_t total_kib, std::uint64_t available_kib, std::uint64_t seq)
{
    MemorySnapshot snapshot;
    snapshot.seq = seq;
    if (total_kib == 0) {
        snapshot.available = false;
        snapshot.reason = "unavailable";
        return snapshot;
    }
    if (available_kib > total_kib)
        available_kib = total_kib;
    const std::uint64_t used = total_kib - available_kib;
    snapshot.available = true;
    snapshot.percent = static_cast<int>((used * 100) / total_kib);
    if (snapshot.percent < 0)
        snapshot.percent = 0;
    if (snapshot.percent > 100)
        snapshot.percent = 100;
    snapshot.text = memory_used_text(used);
    return snapshot;
}

MemorySnapshot read_memory(std::uint64_t seq)
{
    std::ifstream in("/proc/meminfo");
    if (!in)
        return memory_from_kib(0, 0, seq);
    std::uint64_t total = 0;
    std::uint64_t available = 0;
    bool have_available = false;
    std::uint64_t free_kib = 0;
    std::uint64_t buffers = 0;
    std::uint64_t cached = 0;
    std::uint64_t reclaimable = 0;
    std::uint64_t shmem = 0;
    std::string line;
    while (std::getline(in, line)) {
        if (line.compare(0, 9, "MemTotal:") == 0)
            total = parse_kib(line);
        else if (line.compare(0, 13, "MemAvailable:") == 0) {
            available = parse_kib(line);
            have_available = true;
        } else if (line.compare(0, 8, "MemFree:") == 0)
            free_kib = parse_kib(line);
        else if (line.compare(0, 8, "Buffers:") == 0)
            buffers = parse_kib(line);
        else if (line.compare(0, 7, "Cached:") == 0)
            cached = parse_kib(line);
        else if (line.compare(0, 14, "SReclaimable:") == 0)
            reclaimable = parse_kib(line);
        else if (line.compare(0, 6, "Shmem:") == 0)
            shmem = parse_kib(line);
    }
    if (!have_available) {
        const std::uint64_t sum = free_kib + buffers + cached + reclaimable;
        available = sum > shmem ? sum - shmem : 0;
    }
    return memory_from_kib(total, available, seq);
}

std::string memory_json(const MemorySnapshot &snapshot)
{
    if (!snapshot.available)
        return json_unavailable("memory", snapshot.seq, snapshot.reason.c_str());
    JsonWriter writer;
    writer.begin_object();
    writer.key("source");
    writer.string("memory");
    writer.key("seq");
    writer.integer(static_cast<long long>(snapshot.seq));
    writer.key("available");
    writer.boolean(true);
    writer.key("percent");
    writer.integer(snapshot.percent);
    writer.key("text");
    writer.string(snapshot.text);
    writer.end_object();
    return writer.str();
}

std::string memory_label(const MemorySnapshot &snapshot)
{
    if (!snapshot.available || snapshot.text.empty())
        return kLabelUnavailable;
    return snapshot.text;
}
