#include "data/actions.h"

#include <chrono>
#include <string>
#include <vector>

#include <poll.h>
#include <pwd.h>
#include <signal.h>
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

bool path_has_dir(const std::string &path, const std::string &dir)
{
    std::string item;
    for (std::size_t i = 0; i <= path.size(); ++i) {
        if (i == path.size() || path[i] == ':') {
            if (item == dir)
                return true;
            item.clear();
        } else {
            item.push_back(path[i]);
        }
    }
    return false;
}

// The session exports UP_ROOT and puts its bin on PATH. A bar started without
// that environment would spawn menu actions that exit immediately.
std::vector<std::string> command_environment()
{
    std::vector<std::string> env;
    std::string path;
    std::string root;
    bool have_path = false;
    bool have_root = false;
    if (environ != nullptr) {
        for (char **item = environ; *item != nullptr; ++item) {
            const std::string row(*item);
            if (row.compare(0, 5, "PATH=") == 0) {
                have_path = true;
                path = row.substr(5);
            } else if (row.compare(0, 8, "UP_ROOT=") == 0) {
                have_root = true;
                root = row.substr(8);
            }
            env.push_back(row);
        }
    }
    if (!have_root || root.empty()) {
        root = "/usr/local/share/up";
        env.push_back("UP_ROOT=" + root);
    }
    const std::string bin = root + "/bin";
    if (!have_path) {
        env.push_back("PATH=" + bin + ":/usr/local/bin:/usr/bin:/bin");
    } else if (!path_has_dir(path, bin)) {
        for (std::string &row : env) {
            if (row.compare(0, 5, "PATH=") == 0)
                row = "PATH=" + bin + ":" + path;
        }
    }
    return env;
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
    const std::vector<std::string> env_store = command_environment();
    std::vector<char *> envp;
    envp.reserve(env_store.size() + 1);
    for (const std::string &row : env_store)
        envp.push_back(const_cast<char *>(row.c_str()));
    envp.push_back(nullptr);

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
    const int rc = posix_spawnp(&pid, argv[0].c_str(), &actions, &attr, ptrs.data(), envp.data());
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attr);
    if (rc != 0)
        return false;
    if (child_pid != nullptr)
        *child_pid = static_cast<int>(pid);
    return true;
}

} // namespace

bool volume_level_id(const std::string &id, int *percent)
{
    const std::string prefix = "volume-set-";
    if (id.size() <= prefix.size() || id.compare(0, prefix.size(), prefix) != 0)
        return false;
    const std::string rest = id.substr(prefix.size());
    if (rest.empty() || rest.size() > 3)
        return false;
    if (rest.size() > 1 && rest[0] == '0')
        return false;
    int value = 0;
    for (unsigned char c : rest) {
        if (c < '0' || c > '9')
            return false;
        value = value * 10 + static_cast<int>(c - '0');
    }
    if (value > 100)
        return false;
    if (percent != nullptr)
        *percent = value;
    return true;
}

bool known_command(const std::string &id)
{
    return id == "system-menu" || id == "system-monitor" || id == "disk-usage" || id == "wifi"
        || internal_volume(id);
}

bool internal_volume(const std::string &id)
{
    return id == "volume-up" || id == "volume-down" || id == "volume-toggle-mute" || volume_level_id(id, nullptr);
}

std::vector<std::string> command_argv(const std::string &id, const std::string &home)
{
    const std::string prefix = home_prefix(home);
    if (id == "system-menu")
        return {"/usr/local/share/up/configs/scripts/system-menu.sh"};
    if (id == "system-monitor")
        return {"dex", "--term", "alacritty", prefix + "/.local/share/applications/system-monitor.desktop"};
    if (id == "disk-usage")
        return {"alacritty", "--class", "up-disk", "-e", "ncdu", prefix};
    if (id == "wifi")
        return {"dex", "--term", "alacritty", prefix + "/.local/share/applications/wifi-controls.desktop"};
    return {};
}

bool disk_terminal_cmdline(const std::string &cmdline)
{
    std::vector<std::string> args;
    std::string current;
    for (unsigned char c : cmdline) {
        if (c == '\0') {
            if (!current.empty())
                args.push_back(std::move(current));
            current.clear();
        } else {
            current.push_back(static_cast<char>(c));
        }
    }
    if (!current.empty())
        args.push_back(std::move(current));
    if (args.empty())
        return false;
    const std::string &bin = args[0];
    const auto slash = bin.rfind('/');
    const std::string base = slash == std::string::npos ? bin : bin.substr(slash + 1);
    if (base != "alacritty")
        return false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string &arg = args[i];
        const auto arg_slash = arg.rfind('/');
        const std::string arg_base = arg_slash == std::string::npos ? arg : arg.substr(arg_slash + 1);
        if (arg_base == "ncdu")
            return true;
        if (arg == "--class=up-disk")
            return true;
        if (arg == "--class" && i + 1 < args.size() && args[i + 1] == "up-disk")
            return true;
    }
    return false;
}

bool argv_uses_shell(const std::vector<std::string> &argv)
{
    for (const std::string &arg : argv) {
        if (arg == "-c" || arg == "-lc" || arg == "sh" || arg == "bash" || arg == "dash" || arg == "/bin/sh"
            || arg == "/usr/bin/sh" || arg == "/bin/bash" || arg == "/usr/bin/bash" || arg == "/bin/dash"
            || arg == "/usr/bin/dash")
            return true;
    }
    return false;
}

std::vector<std::string> workspace_show_argv(const std::string &output, int index)
{
    if (output.empty() || index < 1 || index > 100)
        return {};
    return {"/usr/local/bin/up-desk", "show", output, std::to_string(index)};
}

namespace {

std::string trimmed_name(const std::string &text)
{
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && (text[begin] == ' ' || text[begin] == '\t'))
        ++begin;
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t'))
        --end;
    return text.substr(begin, end - begin);
}

bool name_text_ok(const std::string &text)
{
    if (text.empty() || text.size() > 24)
        return false;
    for (unsigned char c : text) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' '
            || c == '-';
        if (!ok)
            return false;
    }
    return true;
}

} // namespace

std::vector<std::string> workspace_name_argv(int index, const std::string &text)
{
    if (!desk_name_index_ok(index))
        return {};
    const std::string trimmed = trimmed_name(text);
    if (trimmed.empty())
        return {"/usr/local/bin/up-desk", "name", std::to_string(index)};
    if (!name_text_ok(trimmed))
        return {};
    return {"/usr/local/bin/up-desk", "name", std::to_string(index), trimmed};
}

std::vector<std::string> workspace_split_argv(const std::vector<int> &counts)
{
    int sum = 0;
    for (int count : counts) {
        if (count < 1)
            return {};
        sum += count;
    }
    if (sum != desk_pool(static_cast<int>(counts.size())))
        return {};
    std::vector<std::string> argv = {"/usr/local/bin/up-desk", "split"};
    for (int count : counts)
        argv.push_back(std::to_string(count));
    return argv;
}

std::string passwd_home()
{
    const passwd *entry = getpwuid(getuid());
    if (entry == nullptr || entry->pw_dir == nullptr)
        return {};
    return entry->pw_dir;
}

bool ActionRunner::replace_argv(const std::string &id, const std::vector<std::string> &argv)
{
    // A drag must not become a spawn. Level ids stay internal.
    if (volume_level_id(id, nullptr))
        return false;
    if (!known_command(id) || argv.empty() || argv.size() > 8 || argv_uses_shell(argv))
        return false;
    for (const std::string &arg : argv) {
        if (arg.size() > 256)
            return false;
    }
    replacements_[id] = argv;
    return true;
}

bool ActionRunner::uses_replacement(const std::string &id) const
{
    return replacements_.find(id) != replacements_.end();
}

std::vector<std::string> ActionRunner::argv_for(const std::string &id, const std::string &home) const
{
    const auto found = replacements_.find(id);
    if (found != replacements_.end()) {
        if (argv_uses_shell(found->second))
            return {};
        return found->second;
    }
    if (internal_volume(id))
        return {};
    const std::vector<std::string> argv = command_argv(id, home);
    if (argv_uses_shell(argv))
        return {};
    return argv;
}

CommandKind ActionRunner::classify(const std::string &id, const std::string &home) const
{
    if (!known_command(id))
        return CommandKind::Unknown;
    if (!argv_for(id, home).empty())
        return CommandKind::Spawn;
    if (internal_volume(id) && replacements_.find(id) == replacements_.end())
        return CommandKind::Internal;
    return CommandKind::Unbound;
}

bool ActionRunner::request(const ShellRequest &req)
{
    if (req.kind != RequestKind::Spawn && req.kind != RequestKind::Internal)
        return false;
    if (req.argv.empty() || argv_uses_shell(req.argv))
        return false;
    recorded.push_back(req.argv);
    if (hook != nullptr) {
        hook(req.argv, hook_user);
        return true;
    }
    if (req.kind == RequestKind::Internal)
        return true;
    int pid = -1;
    if (!spawn_no_shell(req.argv, &pid))
        return false;
    if (pid > 0) {
        child_pids_.push_back(pid);
        last_pid_ = pid;
    }
    ++posix_spawns;
    return true;
}

bool ActionRunner::spawn_argv(const std::vector<std::string> &argv)
{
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
    if (pid > 0) {
        child_pids_.push_back(pid);
        last_pid_ = pid;
    }
    ++posix_spawns;
    return true;
}

bool ActionRunner::show_workspace(const std::string &output, int index)
{
    return spawn_argv(workspace_show_argv(output, index));
}

bool ActionRunner::run(const std::string &id, const std::string &home)
{
    const std::vector<std::string> argv = argv_for(id, home);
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
    if (pid > 0) {
        child_pids_.push_back(pid);
        last_pid_ = pid;
    }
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

bool ActionRunner::last_spawn_running()
{
    if (last_pid_ <= 0)
        return false;
    int status = 0;
    const pid_t result = waitpid(last_pid_, &status, WNOHANG);
    if (result == 0)
        return true;
    last_pid_ = -1;
    reap();
    return false;
}

void ActionRunner::wait_children()
{
    wait_children(1000);
}

void ActionRunner::wait_children(int milliseconds)
{
    if (milliseconds < 0)
        milliseconds = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
    while (last_spawn_running() && std::chrono::steady_clock::now() < deadline)
        poll(nullptr, 0, 20);
    reap();
}
