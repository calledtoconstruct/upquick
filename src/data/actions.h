#pragma once

#include <string>
#include <vector>

// Default argv for one stored id. Empty for unknown and internal volume ids.
// home is the passwd home, not a shell expansion.
std::vector<std::string> command_argv(const std::string &id, const std::string &home);

// True when an argv token is a shell or -c. Substring matches do not count.
bool argv_uses_shell(const std::vector<std::string> &argv);

std::string passwd_home();

// Records every argv it accepts. posix_spawnp runs only when hook is null.
class ActionRunner {
public:
    using Hook = void (*)(const std::vector<std::string> &argv, void *user);

    Hook hook = nullptr;
    void *hook_user = nullptr;
    std::vector<std::vector<std::string>> recorded;
    int posix_spawns = 0;

    bool run(const std::string &id, const std::string &home);
    void reap();

private:
    std::vector<int> child_pids_;
};
