#include "data/cpu.h"

#include "bar/icons.h"
#include "data/json.h"

#include <cstdio>
#include <fstream>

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

CpuSnapshot cpu_from_percent(int percent, std::uint64_t seq)
{
    CpuSnapshot snapshot;
    snapshot.seq = seq;
    snapshot.available = true;
    snapshot.percent = clamp_percent(percent);
    return snapshot;
}

CpuSnapshot cpu_unavailable(std::uint64_t seq)
{
    CpuSnapshot snapshot;
    snapshot.seq = seq;
    snapshot.available = false;
    snapshot.reason = "unavailable";
    return snapshot;
}

int cpu_percent_delta(const CpuTimes &previous, const CpuTimes &next)
{
    if (!previous.ok || !next.ok || next.total < previous.total || next.idle < previous.idle)
        return 0;
    const std::uint64_t total = next.total - previous.total;
    const std::uint64_t idle = next.idle - previous.idle;
    if (total == 0 || idle >= total)
        return 0;
    const int percent = static_cast<int>(((total - idle) * 100) / total);
    if (percent < 0)
        return 0;
    if (percent > 100)
        return 100;
    return percent;
}

CpuTimes read_cpu_times()
{
    CpuTimes times;
    std::ifstream in("/proc/stat");
    if (!in)
        return times;
    std::string line;
    while (std::getline(in, line)) {
        if (line.compare(0, 4, "cpu ") != 0)
            continue;
        unsigned long long user = 0;
        unsigned long long nice = 0;
        unsigned long long system = 0;
        unsigned long long idle = 0;
        unsigned long long iowait = 0;
        unsigned long long irq = 0;
        unsigned long long softirq = 0;
        unsigned long long steal = 0;
        const int count = std::sscanf(line.c_str(), "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &user,
                                       &nice, &system, &idle, &iowait, &irq, &softirq, &steal);
        if (count < 4)
            return times;
        times.idle = idle + iowait;
        times.total = user + nice + system + idle + iowait + irq + softirq + steal;
        times.ok = true;
        return times;
    }
    return times;
}

std::string cpu_json(const CpuSnapshot &snapshot)
{
    if (!snapshot.available)
        return json_unavailable("cpu", snapshot.seq, snapshot.reason.c_str());
    JsonWriter writer;
    writer.begin_object();
    writer.key("source");
    writer.string("cpu");
    writer.key("seq");
    writer.integer(static_cast<long long>(snapshot.seq));
    writer.key("available");
    writer.boolean(true);
    writer.key("percent");
    writer.integer(snapshot.percent);
    writer.end_object();
    return writer.str();
}

std::string cpu_label(const CpuSnapshot &snapshot)
{
    if (!snapshot.available)
        return kLabelUnavailable;
    char buf[8];
    std::snprintf(buf, sizeof buf, "%2d%%", snapshot.percent);
    return buf;
}
