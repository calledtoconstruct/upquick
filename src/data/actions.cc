#include "data/actions.h"

#include <string>
#include <vector>

#include <pwd.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

namespace {

std::string home_prefix(const std::string &home)
{
    std::string prefix = home;
    while (prefix.size() > 1 && prefix.back() == '/')
        prefix.pop_back();
    return prefix;
}

bool spawn_no_shell(const std::vector<std::string> &argv, int *child_pid)
{
    if (argv.empty() || argv_uses_shell(argv))
        return false;
    std::vector<char *> ptrs;
    ptrs.reserve(argv.size() + 1);
    for (const std::string &arg : argv)
        ptrs.push_back(const_cast<char *>(arg.c_str()));
    ptrs.push_back(nullptr);

    posix_spawnattr_t attr;
    if (posix_spawnattr_init(&attr) != 0)
        return false;
#ifdef POSIX_SPAWN_CLOEXEC_DEFAULT
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT);
#endif
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions) != 0) {
        posix_spawnattr_destroy(&attr);
        return false;
    }
    pid_t pid = 0;
    // PATH search for dex and alacritty. Not a shell, and there is no -c.
    const int rc = posix_spawnp(&pid, argv[0].c_str(), &actions, &attr, ptrs.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attr);
    if (rc != 0)
        return false;
    if (child_pid != nullptr)
        *child_pid = static_cast<int>(pid);
    return true;
}

} // namespace

std::vector<std::string> command_argv(const std::string &id, const std::string &home)
{
    const std::string prefix = home_prefix(home);
    if (id == "system-menu")
        return {"/usr/local/share/up/configs/scripts/system-menu.sh"};
    if (id == "system-monitor")
        return {"dex", prefix + "/.local/share/applications/system-monitor.desktop"};
    if (id == "disk-usage")
        return {"alacritty", "-e", "ncdu", prefix};
    if (id == "wifi")
        return {"dex", prefix + "/.local/share/applications/wifi-controls.desktop"};
    return {};
}

bool argv_uses_shell(const std::vector<std::string> &argv)
{
    for (const std::string &arg : argv) {
        if (arg == "-c" || arg == "sh" || arg == "bash" || arg == "dash" || arg == "/bin/sh"
            || arg == "/usr/bin/sh" || arg == "/bin/bash" || arg == "/usr/bin/bash" || arg == "/bin/dash")
            return true;
    }
    return false;
}

std::string passwd_home()
{
    const passwd *entry = getpwuid(getuid());
    if (entry == nullptr || entry->pw_dir == nullptr)
        return {};
    return entry->pw_dir;
}

bool ActionRunner::run(const std::string &id, const std::string &home)
{
    const std::vector<std::string> argv = command_argv(id, home);
    if (argv.empty() || argv_uses_shell(argv))
        return false;
    recorded.push_back(argv);
    if (hook != nullptr) {
        hook(argv, hook_user);
        return true;
    }
    int pid = -1;
    if (!spawn_no_shell(argv, &pid))
        return false;
    if (pid > 0)
        child_pids_.push_back(pid);
    ++posix_spawns;
    return true;
}

void ActionRunner::reap()
{
    std::vector<int> live;
    for (int pid : child_pids_) {
        int status = 0;
        const pid_t result = waitpid(pid, &status, WNOHANG);
        if (result == 0)
            live.push_back(pid);
    }
    child_pids_.swap(live);
}
