#include "bar/placement.h"

namespace {

bool line_has_connected(const std::string &line)
{
    // Same needle as `grep ' connected'`. "disconnected" does not match.
    return line.find(" connected") != std::string::npos;
}

std::string first_field(const std::string &line)
{
    std::size_t begin = 0;
    while (begin < line.size() && (line[begin] == ' ' || line[begin] == '\t'))
        ++begin;
    std::size_t end = begin;
    while (end < line.size() && line[end] != ' ' && line[end] != '\t')
        ++end;
    return line.substr(begin, end - begin);
}

} // namespace

std::string monitor_pin(const std::string &monitor_env,
                        bool xrandr_on_path,
                        const std::string &xrandr_query)
{
    if (!monitor_env.empty())
        return monitor_env;
    if (!xrandr_on_path)
        return {};

    int connected = 0;
    std::string only_name;
    std::size_t cursor = 0;
    while (cursor <= xrandr_query.size()) {
        const std::size_t next = xrandr_query.find('\n', cursor);
        std::string line = xrandr_query.substr(
            cursor, next == std::string::npos ? std::string::npos : next - cursor);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line_has_connected(line)) {
            ++connected;
            if (connected == 1)
                only_name = first_field(line);
        }
        if (next == std::string::npos)
            break;
        cursor = next + 1;
    }
    if (connected == 1)
        return only_name;
    return {};
}

std::optional<Output> select_output(const std::string &pin,
                                    const std::vector<Output> &outputs)
{
    const Output *primary = nullptr;
    const Output *first_connected = nullptr;
    for (const Output &output : outputs) {
        if (!output.connected)
            continue;
        if (!pin.empty() && output.name == pin)
            return output;
        if (output.primary && primary == nullptr)
            primary = &output;
        if (first_connected == nullptr)
            first_connected = &output;
    }
    if (primary != nullptr)
        return *primary;
    if (first_connected != nullptr)
        return *first_connected;
    return std::nullopt;
}
