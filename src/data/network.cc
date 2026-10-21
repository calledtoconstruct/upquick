#include "data/network.h"

#include "bar/icons.h"
#include "data/json.h"

#include <cstdio>
#include <fstream>
#include <string>

namespace {

int clamp_signal(int signal)
{
    if (signal < 0)
        return 0;
    if (signal > 100)
        return 100;
    return signal;
}

bool name_ok(const std::string &name)
{
    return !name.empty() && name != "." && name != ".." && name.find('/') == std::string::npos;
}

bool iface_up(const std::string &name)
{
    if (!name_ok(name))
        return false;
    std::ifstream in("/sys/class/net/" + name + "/operstate");
    if (!in)
        return false;
    std::string state;
    std::getline(in, state);
    while (!state.empty() && (state.back() == '\n' || state.back() == '\r'))
        state.pop_back();
    return state == "up";
}

} // namespace

NetworkSnapshot network_from_reading(const WirelessReading &reading, std::uint64_t seq)
{
    NetworkSnapshot snapshot;
    snapshot.seq = seq;
    snapshot.available = true;
    snapshot.up = reading.up;
    snapshot.signal_known = reading.up && reading.signal_known;
    snapshot.signal = snapshot.signal_known ? clamp_signal(reading.signal) : 0;
    return snapshot;
}

NetworkSnapshot read_network(std::uint64_t seq)
{
    std::ifstream in("/proc/net/wireless");
    WirelessReading chosen;
    bool have = false;
    bool have_up = false;
    std::string line;
    int line_no = 0;
    while (std::getline(in, line)) {
        ++line_no;
        if (line_no <= 2)
            continue;
        char name[64];
        unsigned int status = 0;
        double link = 0;
        double level = 0;
        double noise = 0;
        name[0] = '\0';
        const int count = std::sscanf(line.c_str(), " %63[^:]: %x %lf %lf %lf", name, &status, &link,
                                       &level, &noise);
        (void)status;
        (void)level;
        (void)noise;
        if (count < 3)
            continue;
        const std::string iface = name;
        if (!name_ok(iface))
            continue;
        WirelessReading one;
        one.up = iface_up(iface);
        one.signal_known = true;
        one.signal = clamp_signal(static_cast<int>(link));
        if (!have) {
            chosen = one;
            have = true;
        }
        if (one.up && !have_up) {
            chosen = one;
            have_up = true;
        }
    }
    if (!have) {
        chosen.up = false;
        chosen.signal_known = false;
        chosen.signal = 0;
    }
    return network_from_reading(chosen, seq);
}

std::string network_json(const NetworkSnapshot &snapshot)
{
    if (!snapshot.available)
        return json_unavailable("network", snapshot.seq, snapshot.reason.c_str());
    JsonWriter writer;
    writer.begin_object();
    writer.key("source");
    writer.string("network");
    writer.key("seq");
    writer.integer(static_cast<long long>(snapshot.seq));
    writer.key("available");
    writer.boolean(true);
    writer.key("up");
    writer.boolean(snapshot.up);
    writer.key("signal");
    if (snapshot.signal_known)
        writer.integer(snapshot.signal);
    else
        writer.null();
    writer.end_object();
    return writer.str();
}

std::string network_label(const NetworkSnapshot &snapshot)
{
    if (!snapshot.available || !snapshot.up)
        return "down";
    if (!snapshot.signal_known)
        return "down";
    return std::to_string(snapshot.signal) + "%";
}

bool network_label_urgent(const NetworkSnapshot &snapshot)
{
    return !snapshot.available || !snapshot.up || !snapshot.signal_known;
}
