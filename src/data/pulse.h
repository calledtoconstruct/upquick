#pragma once

#include "data/volume.h"

#include <cstdint>

class PulseVolume {
public:
    PulseVolume();
    ~PulseVolume();
    PulseVolume(const PulseVolume &) = delete;
    PulseVolume &operator=(const PulseVolume &) = delete;

    void start();
    void iterate();
    void set_local(const VolumeSink &sink);
    void apply(const VolumeSink &sink);

    const VolumeSink &sink() const;
    bool pending() const;
    std::uint64_t generation() const;

private:
    struct Impl;
    Impl *impl_;
};
