#pragma once

#include <cstdint>
#include <string>

struct CpuTimes {
    bool ok = false;
    std::uint64_t idle = 0;
    std::uint64_t total = 0;
};

struct CpuSnapshot {
    std::uint64_t seq = 0;
    bool available = false;
    std::string reason;
    int percent = 0;
};

CpuSnapshot cpu_from_percent(int percent, std::uint64_t seq);
CpuSnapshot cpu_unavailable(std::uint64_t seq);
int cpu_percent_delta(const CpuTimes &previous, const CpuTimes &next);
CpuTimes read_cpu_times();
std::string cpu_json(const CpuSnapshot &snapshot);
std::string cpu_label(const CpuSnapshot &snapshot);
