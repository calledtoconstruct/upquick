#include "data/network.h"

#include "bar/icons.h"
#include "data/json.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>

#include <dirent.h>
#include <linux/wireless.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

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

std::string net_path(const char *path)
{
    const char *root = std::getenv("UPQUICK_NET_ROOT");
    if (root == nullptr || root[0] == '\0')
        return path;
    return std::string(root) + path;
}

bool iface_up(const std::string &name)
{
    if (!name_ok(name))
        return false;
    std::ifstream in(net_path(("/sys/class/net/" + name + "/operstate").c_str()));
    if (!in)
        return false;
    std::string state;
    std::getline(in, state);
    while (!state.empty() && (state.back() == '\n' || state.back() == '\r'))
        state.pop_back();
    return state == "up";
}

static_assert(sizeof(iw_statistics) <= 65535u, "iw_statistics fits in iw_point.length");
static_assert(sizeof(iw_range) <= 65535u, "iw_range fits in iw_point.length");

int proc_link_quality(double link)
{
    if (!(link > 0.0))
        return 0;
    if (link > 255.0)
        return 255;
    return static_cast<int>(link);
}

bool set_iw_name(iwreq *req, const std::string &name)
{
    if (req == nullptr || name.empty() || name.size() >= static_cast<std::size_t>(IFNAMSIZ))
        return false;
    *req = {};
    std::memcpy(req->ifr_ifrn.ifrn_name, name.data(), name.size());
    return true;
}

// On success, quality is qual.qual and max_quality is max_qual.qual.
// The name is only the ioctl argument.
bool read_iw_quality(int fd, const std::string &name, int *quality, int *max_quality)
{
    if (fd < 0 || quality == nullptr || max_quality == nullptr)
        return false;
    iwreq req{};
    if (!set_iw_name(&req, name))
        return false;

    iw_statistics stats{};
    req.u.data.pointer = &stats;
    req.u.data.length = static_cast<std::uint16_t>(sizeof stats);
    req.u.data.flags = 0;
    if (::ioctl(fd, SIOCGIWSTATS, &req) < 0)
        return false;

    iw_range range{};
    if (!set_iw_name(&req, name))
        return false;
    req.u.data.pointer = &range;
    req.u.data.length = static_cast<std::uint16_t>(sizeof range);
    req.u.data.flags = 0;
    if (::ioctl(fd, SIOCGIWRANGE, &req) < 0)
        return false;

    *quality = static_cast<int>(stats.qual.qual);
    *max_quality = static_cast<int>(range.max_qual.qual);
    return true;
}

}

int wireless_signal_percent(int quality, int max_quality)
{
    if (max_quality <= 0)
        max_quality = 70;
    if (quality <= 0)
        return 0;
    const long long maxq = max_quality;
    // Half up. Truncating 69/70 would publish 98 for a nearly full link.
    const long long percent = (static_cast<long long>(quality) * 100 + maxq / 2) / maxq;
    if (percent > 100)
        return 100;
    return static_cast<int>(percent);
}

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
    const int fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    std::ifstream in(net_path("/proc/net/wireless"));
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
        int quality = proc_link_quality(link);
        int max_quality = 70;
        if (!read_iw_quality(fd, iface, &quality, &max_quality)) {
            quality = proc_link_quality(link);
            max_quality = 70;
        }
        one.signal = wireless_signal_percent(quality, max_quality);
        if (!have) {
            chosen = one;
            have = true;
        }
        if (one.up && !have_up) {
            chosen = one;
            have_up = true;
        }
    }
    if (!have_up) {
        DIR *dir = ::opendir(net_path("/sys/class/net").c_str());
        if (dir != nullptr) {
            while (dirent *entry = ::readdir(dir)) {
                const std::string iface = entry->d_name;
                if (!name_ok(iface) || iface == "lo")
                    continue;
                const std::string base = "/sys/class/net/" + iface;
                if (::access(net_path((base + "/wireless").c_str()).c_str(), F_OK) == 0
                    || ::access(net_path((base + "/phy80211").c_str()).c_str(), F_OK) == 0)
                    continue;
                if (!iface_up(iface))
                    continue;
                chosen.up = true;
                chosen.signal_known = false;
                chosen.signal = 0;
                have = true;
                have_up = true;
                break;
            }
            ::closedir(dir);
        }
    }
    if (!have) {
        chosen.up = false;
        chosen.signal_known = false;
        chosen.signal = 0;
    }
    if (fd >= 0)
        ::close(fd);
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
        return "up";
    return std::to_string(snapshot.signal) + "%";
}

bool network_label_urgent(const NetworkSnapshot &snapshot)
{
    return !snapshot.available || !snapshot.up;
}
