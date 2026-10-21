#pragma once

#include <optional>
#include <string>
#include <vector>

// One RandR output, in the order xrandr --query lists them.
struct Output {
    std::string name;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    bool connected = false;
    bool primary = false;
};

// The pin launch.sh exports. Empty means MONITOR is left unset.
// The query is used only when monitor_env is empty and xrandr is on PATH.
// This step does not read the RandR primary.
std::string monitor_pin(const std::string &monitor_env,
                        bool xrandr_on_path,
                        const std::string &xrandr_query);

// Pin if that output is connected. Otherwise the connected primary, otherwise
// the first connected output. Empty when nothing is connected.
std::optional<Output> select_output(const std::string &pin,
                                    const std::vector<Output> &outputs);
