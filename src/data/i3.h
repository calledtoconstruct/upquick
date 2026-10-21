#pragma once

#include <cstdint>
#include <string>
#include <vector>

// index is i3's workspace num (polybar %index% with index-sort), not a visible-list position.
struct I3Workspace {
    std::string name;
    int index = 0;
    bool focused = false;
    bool visible = false;
    bool urgent = false;
};

struct I3Snapshot {
    std::uint64_t seq = 0;
    bool available = false;
    std::string reason;
    std::string mode = "default";
    std::vector<I3Workspace> workspaces;
};

enum class I3Phase { Pending, Up, Down };

I3Snapshot i3_pending(std::uint64_t seq);
I3Snapshot i3_down(std::uint64_t seq);
std::string i3_json(const I3Snapshot &snapshot);

// Copies name, num, focused, visible, and urgent only. Drops output, rect, and titles.
bool i3_parse_workspaces(const std::string &payload, std::vector<I3Workspace> *workspaces);
bool i3_parse_string_field(const std::string &payload, const char *key, std::string *value);

// Exact subscribe body. Window events carry fullscreen only; they are not snapshot fields.
std::string i3_subscribe_payload();

// True when *fullscreen should be written. Reads change and container.fullscreen_mode only.
// "fullscreen_mode" sets the flag from that integer. Any other change sets it only when non-zero.
bool i3_window_fullscreen(const std::string &payload, bool *fullscreen);

std::vector<I3Workspace> workspaces_by_index(std::vector<I3Workspace> workspaces);
std::string workspace_scroll_name(const std::vector<I3Workspace> &workspaces, int direction);
std::string workspace_command(const std::string &name);

std::string i3_encode(std::uint32_t type, const std::string &payload);

class I3Framer {
public:
    void append(const char *data, std::size_t size);
    bool next(std::uint32_t *type, std::string *payload);
    bool failed() const;

private:
    std::string buffer_;
    bool failed_ = false;
};

// Socket client. connect_path opens the i3 socket. Unit tests do not call it.
class I3Client {
public:
    bool connect_path(const std::string &path);
    void close();
    int fd() const;
    void on_readable();
    bool focus(const std::string &name);

    I3Phase phase() const;
    const std::string &mode() const;
    const std::vector<I3Workspace> &workspaces() const;
    bool fullscreen() const;
    std::uint64_t generation() const;

private:
    bool send_all(const std::string &bytes);
    void handle(std::uint32_t type, const std::string &payload);

    int fd_ = -1;
    I3Framer framer_;
    I3Phase phase_ = I3Phase::Pending;
    std::string mode_ = "default";
    std::vector<I3Workspace> workspaces_;
    std::uint64_t generation_ = 0;
    bool ever_up_ = false;
    bool fullscreen_ = false;
};
