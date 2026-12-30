#pragma once

#include <string>

std::string upquick_lock_path(const char *xdg_runtime_dir,
                              bool runtime_dir_exists,
                              unsigned uid,
                              const char *monitor = nullptr);

bool upquick_lock_fd(int fd, int timeout_ms);

// Holds the lock until destruction. A failed acquire does not map a dock.
class ProcessLock {
public:
    ProcessLock() = default;
    ~ProcessLock();

    ProcessLock(const ProcessLock &) = delete;
    ProcessLock &operator=(const ProcessLock &) = delete;

    bool acquire();
    bool acquire_immediate(bool *busy);
    // The unsuffixed lock. One bar holds it so a later --menu reaches a bar.
    bool acquire_primary();

private:
    int fd_ = -1;
};

std::string upquick_runtime_path(const char *suffix);
bool upquick_write_runtime(const char *suffix, const std::string &body);
bool upquick_take_runtime(const char *suffix, std::string *body);
bool upquick_runtime_present(const char *suffix);
bool upquick_peek_runtime(const char *suffix, std::string *body);
void upquick_clear_runtime(const char *suffix);
