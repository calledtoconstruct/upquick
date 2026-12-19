#include "lock.h"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <string>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

namespace {

constexpr int kLockWaitMs = 2000;

bool runtime_is_directory(const char *path)
{
    if (path == nullptr || path[0] == '\0')
        return false;
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

bool screen_token(const char *monitor)
{
    if (monitor == nullptr || monitor[0] == '\0' || monitor[0] == '-')
        return false;
    const std::size_t length = std::strlen(monitor);
    if (length > 64 || std::strstr(monitor, "..") != nullptr)
        return false;
    for (std::size_t i = 0; i < length; ++i) {
        const char c = monitor[i];
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')
            || c == '.' || c == '_' || c == '+' || c == '-';
        if (!ok)
            return false;
    }
    return true;
}

} // namespace

std::string upquick_lock_path(const char *xdg_runtime_dir,
                              bool runtime_dir_exists,
                              unsigned uid,
                              const char *monitor)
{
    std::string name = "upquick-" + std::to_string(uid);
    if (screen_token(monitor))
        name += std::string("-") + monitor;
    name += ".lock";
    if (runtime_dir_exists && xdg_runtime_dir != nullptr && xdg_runtime_dir[0] != '\0') {
        std::string dir(xdg_runtime_dir);
        while (dir.size() > 1 && dir.back() == '/')
            dir.pop_back();
        return dir + "/" + name;
    }
    return "/tmp/" + name;
}

bool upquick_lock_fd(int fd, int timeout_ms)
{
    if (fd < 0 || timeout_ms < 0)
        return false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    for (;;) {
        if (flock(fd, LOCK_EX | LOCK_NB) == 0)
            return true;
        if (errno != EWOULDBLOCK && errno != EAGAIN)
            return false;
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        const struct timespec step{0, 20 * 1000 * 1000};
        nanosleep(&step, nullptr);
    }
}

ProcessLock::~ProcessLock()
{
    if (fd_ >= 0)
        close(fd_);
}

bool ProcessLock::acquire()
{
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    const char *monitor = getenv("MONITOR");
    const std::string path = upquick_lock_path(
        runtime, runtime_is_directory(runtime), static_cast<unsigned>(getuid()),
        screen_token(monitor) ? monitor : nullptr);
    const int fd = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0)
        return false;
    if (!upquick_lock_fd(fd, kLockWaitMs)) {
        close(fd);
        return false;
    }
    fd_ = fd;
    return true;
}

bool ProcessLock::acquire_primary()
{
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    const std::string path = upquick_lock_path(
        runtime, runtime_is_directory(runtime), static_cast<unsigned>(getuid()));
    const int fd = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0)
        return false;
    if (flock(fd, LOCK_EX | LOCK_NB) == 0) {
        fd_ = fd;
        return true;
    }
    close(fd);
    return false;
}

bool ProcessLock::acquire_immediate(bool *busy)
{
    if (busy != nullptr)
        *busy = false;
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    // Menu and pick signals use the unsuffixed lock, which one bar holds.
    const std::string path = upquick_lock_path(
        runtime, runtime_is_directory(runtime), static_cast<unsigned>(getuid()));
    const int fd = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0)
        return false;
    if (flock(fd, LOCK_EX | LOCK_NB) == 0) {
        fd_ = fd;
        return true;
    }
    const bool held = errno == EWOULDBLOCK || errno == EAGAIN;
    close(fd);
    if (busy != nullptr)
        *busy = held;
    return false;
}

std::string upquick_runtime_path(const char *suffix)
{
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    const std::string name = "upquick-" + std::to_string(static_cast<unsigned>(getuid())) + "."
        + (suffix == nullptr ? std::string("signal") : std::string(suffix));
    if (runtime_is_directory(runtime)) {
        std::string dir(runtime);
        while (dir.size() > 1 && dir.back() == '/')
            dir.pop_back();
        return dir + "/" + name;
    }
    return "/tmp/" + name;
}

bool upquick_write_runtime(const char *suffix, const std::string &body)
{
    if (body.size() > 65536)
        return false;
    const std::string path = upquick_runtime_path(suffix);
    const int fd = open(path.c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0)
        return false;
    std::size_t wrote = 0;
    while (wrote < body.size()) {
        const ssize_t n = write(fd, body.data() + wrote, body.size() - wrote);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            close(fd);
            return false;
        }
        wrote += static_cast<std::size_t>(n);
    }
    close(fd);
    return true;
}

bool upquick_take_runtime(const char *suffix, std::string *body)
{
    if (body != nullptr)
        body->clear();
    const std::string path = upquick_runtime_path(suffix);
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return false;
    std::string text;
    char buf[4096];
    for (;;) {
        const ssize_t n = read(fd, buf, sizeof buf);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            close(fd);
            unlink(path.c_str());
            return false;
        }
        if (n == 0)
            break;
        text.append(buf, static_cast<std::size_t>(n));
        if (text.size() > 65536) {
            text.resize(65536);
            break;
        }
    }
    close(fd);
    unlink(path.c_str());
    if (body != nullptr)
        *body = std::move(text);
    return true;
}

bool upquick_runtime_present(const char *suffix)
{
    const std::string path = upquick_runtime_path(suffix);
    return access(path.c_str(), F_OK) == 0;
}

bool upquick_peek_runtime(const char *suffix, std::string *body)
{
    if (body != nullptr)
        body->clear();
    const std::string path = upquick_runtime_path(suffix);
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return false;
    std::string text;
    char buf[4096];
    for (;;) {
        const ssize_t n = read(fd, buf, sizeof buf);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            close(fd);
            return false;
        }
        if (n == 0)
            break;
        text.append(buf, static_cast<std::size_t>(n));
        if (text.size() > 65536) {
            text.resize(65536);
            break;
        }
    }
    close(fd);
    if (body != nullptr)
        *body = std::move(text);
    return true;
}

void upquick_clear_runtime(const char *suffix)
{
    const std::string path = upquick_runtime_path(suffix);
    unlink(path.c_str());
}
