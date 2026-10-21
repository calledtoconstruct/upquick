#pragma once

#include <chrono>
#include <string>
#include <vector>

// Absolute path of `name` on PATH, or empty when it is missing.
// The walk is the same one the dock used before execve: empty PATH entries
// are skipped, and the first executable match is kept.
std::string executable_path(const char *name);

// stdout from one execve. `text` is set only when the child exits and is
// reaped before `deadline`. `unreaped_pid` is > 0 when that child was
// SIGKILLed and waitpid(WNOHANG) has not collected it yet.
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

// One waitpid(WNOHANG). True when `pid` is no longer our child.
bool reap_child_nowait(int pid);
