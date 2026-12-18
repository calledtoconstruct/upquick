#pragma once

#include <cstdint>
#include <set>
#include <string>
#include <vector>

// index is i3's workspace num, not a visible-list position.
// output is the screen that workspace is on. The JSON snapshot omits it.
struct I3Workspace {
    std::string name;
    std::string output;
    int index = 0;
    bool focused = false;
    bool visible = false;
    bool urgent = false;
    // False until the tree marks a descendant with a positive X window.
    bool occupied = false;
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

// Copies name, num, output, focused, visible, and urgent. Drops rect and titles.
bool i3_parse_workspaces(const std::string &payload, std::vector<I3Workspace> *workspaces);
bool i3_parse_string_field(const std::string &payload, const char *key, std::string *value);

// Exact subscribe body. Window events still update fullscreen ids.
// new, close, and move also refresh the tree so occupied chips can change.
std::string i3_subscribe_payload();

// Sets occupied where a workspace has a descendant with a positive window number.
// A workspace the tree does not contain stays empty. A tree that does not parse leaves the flags alone.
void i3_mark_occupied(const std::string &tree, std::vector<I3Workspace> *workspaces);

// Updates *ids from one window payload. Returns true when emptiness changes.
// "fullscreen_mode" 0 erases that container id. Any other value inserts it.
// Any other change inserts only when fullscreen_mode is non-zero. No numeric id leaves *ids alone.
bool i3_window_fullscreen_ids(const std::string &payload, std::set<int> *ids);

std::vector<I3Workspace> workspaces_by_index(std::vector<I3Workspace> workspaces);
std::string workspace_scroll_name(const std::vector<I3Workspace> &workspaces, int direction);
// Index of the workspace workspace_scroll_name would return. 0 when nothing is selected.
int workspace_scroll_index(const std::vector<I3Workspace> &workspaces, int direction);
std::string workspace_command(const std::string &name);

// True when the command reply is a non-empty array and every success field is true.
bool i3_command_succeeded(const std::string &payload);

// [instance="name"] focus. Empty unless name is [A-Za-z0-9_-]+.
std::string i3_instance_focus_command(const std::string &instance);

// [con_id="id"] focus. Empty unless id is decimal digits.
std::string i3_container_focus_command(const std::string &container_id);

// Container id of the node whose window field equals window_id.
// Walks nodes and floating_nodes. A null window does not match. Empty if none.
std::string i3_container_for_window(const std::string &tree, long long window_id);

// Focus the storage window. instance up-disk first. When that misses and window_id
// is a client window, focus the container that owns it. Its own socket. False if
// nothing was focused.
bool i3_focus_instance(const std::string &socket_path, const std::string &instance);
bool i3_focus_x_window(const std::string &socket_path, long long window_id);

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
    // True while the tracked container-id set is non-empty. Ids are not snapshot fields.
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
    std::set<int> fullscreen_ids_;
};
