#pragma once

#include <map>
#include <string>
#include <vector>

// Built-in ids. Volume ids are internal unless config replaces them.
bool known_command(const std::string &id);
bool internal_volume(const std::string &id);

// Default argv for one stored id. Empty for unknown and internal volume ids.
// home is the passwd home, not a shell expansion.
std::vector<std::string> command_argv(const std::string &id, const std::string &home);

// True when an argv token is a shell or -c. Substring matches do not count.
bool argv_uses_shell(const std::vector<std::string> &argv);

std::string passwd_home();

enum class CommandKind { Unknown, Unbound, Spawn, Internal };

// Records every argv it accepts. posix_spawnp runs only when hook is null.
class ActionRunner {
public:
    using Hook = void (*)(const std::vector<std::string> &argv, void *user);

    Hook hook = nullptr;
    void *hook_user = nullptr;
    std::vector<std::vector<std::string>> recorded;
    int posix_spawns = 0;

    // Stores a replacement. Does not spawn. A shell argv is refused.
    bool replace_argv(const std::string &id, const std::vector<std::string> &argv);
    CommandKind classify(const std::string &id, const std::string &home) const;
    bool run(const std::string &id, const std::string &home);
    void reap();

private:
    std::vector<std::string> argv_for(const std::string &id, const std::string &home) const;

    std::map<std::string, std::vector<std::string>> replacements_;
    std::vector<int> child_pids_;
};
