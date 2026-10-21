#include "lock.h"

#include <cerrno>
#include <chrono>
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

} // namespace

std::string upquick_lock_path(const char *xdg_runtime_dir,
                              bool runtime_dir_exists,
                              unsigned uid)
{
    const std::string name = "upquick-" + std::to_string(uid) + ".lock";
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
    const std::string path = upquick_lock_path(
        runtime, runtime_is_directory(runtime), static_cast<unsigned>(getuid()));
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
