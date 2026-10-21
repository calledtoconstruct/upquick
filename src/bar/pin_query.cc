#include "bar/pin_query.h"

#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

namespace {

constexpr std::size_t kMaxArgs = 8;

int remaining_ms(std::chrono::steady_clock::time_point deadline)
{
    const auto now = std::chrono::steady_clock::now();
    if (now >= deadline)
        return 0;
    const auto left =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
    if (left <= 0)
        return 0;
    if (left > 1000000)
        return 1000000;
    return static_cast<int>(left);
}

int dup2_retry(int old_fd, int new_fd)
{
    int result = -1;
    do {
        result = dup2(old_fd, new_fd);
    } while (result < 0 && errno == EINTR);
    return result;
}

// Linux close() drops the fd even when it returns EINTR. Do not retry it.
void close_fd(int fd)
{
    if (fd >= 0)
        close(fd);
}

// After fork, Qt threads may hold locks. Only async-signal-safe calls, then execve.
[[noreturn]] void exec_child(int read_fd, int write_fd, const char *path, char *const argv[])
{
    if (dup2_retry(write_fd, STDOUT_FILENO) < 0)
        _exit(127);
    int devnull = -1;
    do {
        devnull = open("/dev/null", O_WRONLY);
    } while (devnull < 0 && errno == EINTR);
    if (devnull >= 0) {
        dup2_retry(devnull, STDERR_FILENO);
        if (devnull != STDERR_FILENO)
            close_fd(devnull);
    }
    if (read_fd != STDOUT_FILENO && read_fd != STDERR_FILENO)
        close_fd(read_fd);
    if (write_fd != STDOUT_FILENO && write_fd != STDERR_FILENO)
        close_fd(write_fd);
    execve(path, argv, ::environ);
    _exit(127);
}

void kill_child(pid_t pid)
{
    if (pid <= 0)
        return;
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (kill(pid, SIGKILL) == 0 || errno != EINTR)
            return;
    }
}

// A few WNOHANG retries, only while `deadline` is still ahead.
bool reap_before(int pid, std::chrono::steady_clock::time_point deadline)
{
    if (reap_child_nowait(pid))
        return true;
    for (int attempt = 0; attempt < 4; ++attempt) {
        const int left = remaining_ms(deadline);
        if (left <= 0)
            break;
        const int slice = left > 10 ? 10 : left;
        poll(nullptr, 0, slice);
        if (reap_child_nowait(pid))
            return true;
    }
    return reap_child_nowait(pid);
}

std::string absolute_match(const std::string &dir, const char *name)
{
    if (dir.empty())
        return {};
    std::string full = dir + "/" + name;
    if (access(full.c_str(), X_OK) != 0)
        return {};
    if (full[0] == '/')
        return full;
    char resolved[PATH_MAX];
    if (realpath(full.c_str(), resolved) == nullptr)
        return {};
    return std::string(resolved);
}

} // namespace

std::string executable_path(const char *name)
{
    const char *path = std::getenv("PATH");
    if (path == nullptr || name == nullptr || name[0] == '\0')
        return {};
    if (std::strchr(name, '/') != nullptr)
        return {};

    std::string directory;
    const char *cursor = path;
    while (*cursor != '\0') {
        if (*cursor == ':') {
            std::string found = absolute_match(directory, name);
            if (!found.empty())
                return found;
            directory.clear();
        } else {
            directory.push_back(*cursor);
        }
        ++cursor;
    }
    return absolute_match(directory, name);
}

bool reap_child_nowait(int pid)
{
    if (pid <= 0)
        return true;
    for (int attempt = 0; attempt < 64; ++attempt) {
        int status = 0;
        const pid_t got = waitpid(static_cast<pid_t>(pid), &status, WNOHANG);
        if (got == static_cast<pid_t>(pid))
            return true;
        if (got < 0) {
            if (errno == EINTR)
                continue;
            return errno == ECHILD;
        }
        return false;
    }
    return false;
}

ProcessCapture capture_process_output(const std::string &absolute_path,
                                      const std::vector<std::string> &args,
                                      std::chrono::steady_clock::time_point deadline)
{
    ProcessCapture result;
    if (absolute_path.empty() || absolute_path[0] != '/')
        return result;
    if (std::chrono::steady_clock::now() >= deadline)
        return result;
    if (args.empty() || args.size() > kMaxArgs)
        return result;

    int pipe_fd[2];
    if (pipe(pipe_fd) != 0)
        return result;
    if (std::chrono::steady_clock::now() >= deadline) {
        close_fd(pipe_fd[0]);
        close_fd(pipe_fd[1]);
        return result;
    }

    char *argv[kMaxArgs + 1];
    for (std::size_t i = 0; i < args.size(); ++i)
        argv[i] = const_cast<char *>(args[i].c_str());
    argv[args.size()] = nullptr;

    const pid_t pid = fork();
    if (pid < 0) {
        close_fd(pipe_fd[0]);
        close_fd(pipe_fd[1]);
        return result;
    }
    if (pid == 0)
        exec_child(pipe_fd[0], pipe_fd[1], absolute_path.c_str(), argv);

    close_fd(pipe_fd[1]);
    const int read_fd = pipe_fd[0];
    const int flags = fcntl(read_fd, F_GETFL);
    if (flags >= 0)
        fcntl(read_fd, F_SETFL, flags | O_NONBLOCK);

    std::string output;
    bool eof = false;
    bool failed = false;
    while (!eof && !failed) {
        const int timeout = remaining_ms(deadline);
        if (timeout <= 0)
            break;
        pollfd pfd{};
        pfd.fd = read_fd;
        pfd.events = POLLIN;
        const int ready = poll(&pfd, 1, timeout);
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            failed = true;
            break;
        }
        if (ready == 0)
            break;
        char buffer[1024];
        const ssize_t count = read(read_fd, buffer, sizeof buffer);
        if (count < 0) {
            if (errno == EINTR || errno == EAGAIN)
                continue;
            failed = true;
            break;
        }
        if (count == 0) {
            eof = true;
            break;
        }
        output.append(buffer, static_cast<std::size_t>(count));
    }
    close_fd(read_fd);

    if (eof && !failed && reap_before(static_cast<int>(pid), deadline)) {
        result.text = std::move(output);
        return result;
    }

    // Deadline is gone, or the child has not exited. Do not block before map.
    kill_child(pid);
    if (!reap_before(static_cast<int>(pid), deadline))
        result.unreaped_pid = static_cast<int>(pid);
    return result;
}
