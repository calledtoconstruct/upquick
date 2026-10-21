#pragma once

#include <cstdint>
#include <string>

struct MemorySnapshot {
    std::uint64_t seq = 0;
    bool available = false;
    std::string reason;
    int percent = 0;
    std::string text;
};

// used text matches polybar %used%: MiB with 0 decimals under 1 GiB, else GiB with 2.
std::string memory_used_text(std::uint64_t used_kib);
MemorySnapshot memory_from_kib(std::uint64_t total_kib, std::uint64_t available_kib, std::uint64_t seq);
MemorySnapshot read_memory(std::uint64_t seq);
std::string memory_json(const MemorySnapshot &snapshot);
std::string memory_label(const MemorySnapshot &snapshot);
