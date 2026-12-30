#pragma once

#include "data/requests.h"

#include <map>
#include <string>
#include <vector>

// volume-set-N stays internal. Config cannot replace it.
bool known_command(const std::string &id);
bool internal_volume(const std::string &id);

bool volume_level_id(const std::string &id, int *percent);

// home is the passwd home, not a shell expansion.
std::vector<std::string> command_argv(const std::string &id, const std::string &home);

// True when cmdline is an alacritty argv that is the storage window.
// cmdline is NUL-separated, as in /proc/<pid>/cmdline. A shell that merely
// contains the letters ncdu does not match. The ncdu process itself does not match.
bool disk_terminal_cmdline(const std::string &cmdline);

// True when an argv token is a shell or -c. Substring matches do not count.
bool argv_uses_shell(const std::vector<std::string> &argv);

std::string passwd_home();

std::vector<std::string> workspace_show_argv(const std::string &output, int index);

inline int desk_pool(int outputs)
{
    if (outputs <= 0)
        return 0;
    if (outputs == 1)
        return 10;
    return 20;
}

inline bool desk_name_index_ok(int index)
{
    return index >= 1 && index <= 20;
}

std::vector<std::string> workspace_name_argv(int index, const std::string &text);

std::vector<std::string> workspace_split_argv(const std::vector<int> &counts);

enum class CommandKind { Unknown, Unbound, Spawn, Internal };

// Records every argv it accepts. posix_spawnp runs only when hook is null.
class ActionRunner {
public:
    using Hook = void (*)(const std::vector<std::string> &argv, void *user);

    Hook hook = nullptr;
    void *hook_user = nullptr;
    std::vector<std::vector<std::string>> recorded;
    int posix_spawns = 0;

    // A shell argv is refused.
    bool replace_argv(const std::string &id, const std::vector<std::string> &argv);
    // True when config replaced this id. The built-in disk-usage focus rule
    // does not apply to a replacement.
    bool uses_replacement(const std::string &id) const;
    CommandKind classify(const std::string &id, const std::string &home) const;
    bool run(const std::string &id, const std::string &home);
    bool show_workspace(const std::string &output, int index);
    // Records argv and spawns it with no shell. A hook does not spawn.
    // False when argv is empty or names a shell. Empty argv is not recorded.
    bool spawn_argv(const std::vector<std::string> &argv);
    // Records argv. posix_spawnp runs only for Spawn when hook is null.
    // Internal records and does not spawn.
    bool request(const ShellRequest &req);
    void reap();
    bool last_spawn_running();
    void wait_children();
    void wait_children(int milliseconds);

private:
    std::vector<std::string> argv_for(const std::string &id, const std::string &home) const;

    std::map<std::string, std::vector<std::string>> replacements_;
    std::vector<int> child_pids_;
    int last_pid_ = -1;
};
