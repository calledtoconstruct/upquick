#pragma once

#include <chrono>
#include <string>
#include <vector>

// Empty PATH entries are skipped.
std::string executable_path(const char *name);

struct ProcessCapture {
    std::string text;
    int unreaped_pid = -1;
};

// Fork only when `absolute_path` is non-empty and `deadline` is still ahead.
// The child execve()s that path and uses only async-signal-safe calls before it.
// Poll and read stop at the deadline. EINTR retries. A child that has not
// exited is SIGKILLed and reaped with WNOHANG only — never a blocking waitpid.
ProcessCapture capture_process_output(const std::string &absolute_path,
                                      const std::vector<std::string> &args,
                                      std::chrono::steady_clock::time_point deadline);

bool reap_child_nowait(int pid);
