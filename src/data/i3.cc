#include "data/i3.h"

#include "data/json.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace {

constexpr std::uint32_t kCommand = 0;
constexpr std::uint32_t kGetWorkspaces = 1;
constexpr std::uint32_t kGetTree = 4;
constexpr std::uint32_t kSubscribe = 2;
constexpr std::uint32_t kGetBindingState = 12;
constexpr std::uint32_t kEventBit = 0x80000000u;
// IPC type 3 is GET_OUTPUTS. A window event is the same number with the high bit set.
constexpr std::uint32_t kWindowEvent = 3;

void append_u32(std::string *out, std::uint32_t value)
{
    out->push_back(static_cast<char>(value & 0xffu));
    out->push_back(static_cast<char>((value >> 8) & 0xffu));
    out->push_back(static_cast<char>((value >> 16) & 0xffu));
    out->push_back(static_cast<char>((value >> 24) & 0xffu));
}

std::uint32_t read_u32(const std::string &bytes, std::size_t offset)
{
    const auto b0 = static_cast<unsigned char>(bytes[offset]);
    const auto b1 = static_cast<unsigned char>(bytes[offset + 1]);
    const auto b2 = static_cast<unsigned char>(bytes[offset + 2]);
    const auto b3 = static_cast<unsigned char>(bytes[offset + 3]);
    return static_cast<std::uint32_t>(b0) | (static_cast<std::uint32_t>(b1) << 8)
        | (static_cast<std::uint32_t>(b2) << 16) | (static_cast<std::uint32_t>(b3) << 24);
}

std::string quote_i3(const std::string &name)
{
    std::string out = "\"";
    for (unsigned char c : name) {
        if (c == '\\' || c == '"')
            out.push_back('\\');
        out.push_back(static_cast<char>(c));
    }
    out.push_back('"');
    return out;
}

} // namespace

I3Snapshot i3_pending(std::uint64_t seq)
{
    I3Snapshot snapshot;
    snapshot.seq = seq;
    snapshot.available = false;
    snapshot.reason = "pending";
    return snapshot;
}

I3Snapshot i3_down(std::uint64_t seq)
{
    I3Snapshot snapshot;
    snapshot.seq = seq;
    snapshot.available = false;
    snapshot.reason = "unavailable";
    return snapshot;
}

std::string i3_json(const I3Snapshot &snapshot)
{
    if (!snapshot.available)
        return json_unavailable("i3", snapshot.seq, snapshot.reason.c_str());
    JsonWriter writer;
    writer.begin_object();
    writer.key("source");
    writer.string("i3");
    writer.key("seq");
    writer.integer(static_cast<long long>(snapshot.seq));
    writer.key("available");
    writer.boolean(true);
    writer.key("mode");
    writer.string(snapshot.mode);
    writer.key("workspaces");
    writer.begin_array();
    for (const I3Workspace &workspace : snapshot.workspaces) {
        writer.begin_object();
        writer.key("name");
        writer.string(workspace.name);
        writer.key("index");
        writer.integer(workspace.index);
        writer.key("focused");
        writer.boolean(workspace.focused);
        writer.key("visible");
        writer.boolean(workspace.visible);
        writer.key("urgent");
        writer.boolean(workspace.urgent);
        writer.end_object();
    }
    writer.end_array();
    writer.end_object();
    return writer.str();
}

std::string i3_subscribe_payload()
{
    return "[\"workspace\",\"mode\",\"window\"]";
}

bool i3_window_fullscreen_ids(const std::string &payload, std::set<int> *ids)
{
    if (ids == nullptr)
        return false;
    JsonValue root;
    if (!json_parse(payload, &root) || root.type != JsonValue::Type::Object)
        return false;
    const JsonValue *change = root.find("change");
    if (change == nullptr || change->type != JsonValue::Type::String)
        return false;
    const JsonValue *container = root.find("container");
    if (container == nullptr)
        return false;
    const JsonValue *id_value = container->find("id");
    if (id_value == nullptr || id_value->type != JsonValue::Type::Number)
        return false;
    const JsonValue *mode = container->find("fullscreen_mode");
    if (mode == nullptr || mode->type != JsonValue::Type::Number)
        return false;
    const int id = id_value->as_int(0);
    const int value = mode->as_int(0);
    const bool was_full = !ids->empty();
    if (change->text == "fullscreen_mode") {
        if (value == 0)
            ids->erase(id);
        else
            ids->insert(id);
    } else if (value != 0) {
        ids->insert(id);
    } else {
        return false;
    }
    return was_full != !ids->empty();
}

bool i3_parse_workspaces(const std::string &payload, std::vector<I3Workspace> *workspaces)
{
    if (workspaces == nullptr)
        return false;
    JsonValue root;
    if (!json_parse(payload, &root) || root.type != JsonValue::Type::Array)
        return false;
    std::vector<I3Workspace> parsed;
    for (const JsonValue &item : root.array) {
        if (item.type != JsonValue::Type::Object)
            continue;
        const JsonValue *num = item.find("num");
        const JsonValue *name = item.find("name");
        if (num == nullptr || name == nullptr || num->type != JsonValue::Type::Number
            || name->type != JsonValue::Type::String)
            continue;
        I3Workspace workspace;
        workspace.index = num->as_int(0);
        workspace.name = name->text;
        if (const JsonValue *output = item.find("output")) {
            if (output->type == JsonValue::Type::String)
                workspace.output = output->text;
        }
        if (const JsonValue *focused = item.find("focused"))
            workspace.focused = focused->as_bool(false);
        if (const JsonValue *visible = item.find("visible"))
            workspace.visible = visible->as_bool(false);
        if (const JsonValue *urgent = item.find("urgent"))
            workspace.urgent = urgent->as_bool(false);
        parsed.push_back(std::move(workspace));
    }
    *workspaces = std::move(parsed);
    return true;
}

namespace {

bool positive_window(const JsonValue &node)
{
    if (node.type != JsonValue::Type::Object)
        return false;
    const JsonValue *window = node.find("window");
    return window != nullptr && window->type == JsonValue::Type::Number && std::isfinite(window->number)
        && window->number > 0;
}

bool subtree_has_window(const JsonValue &node)
{
    if (node.type != JsonValue::Type::Object)
        return false;
    if (positive_window(node))
        return true;
    const char *lists[] = {"nodes", "floating_nodes"};
    for (const char *key : lists) {
        const JsonValue *list = node.find(key);
        if (list == nullptr || list->type != JsonValue::Type::Array)
            continue;
        for (const JsonValue &child : list->array) {
            if (subtree_has_window(child))
                return true;
        }
    }
    return false;
}

void mark_workspace_nodes(const JsonValue &node, std::vector<I3Workspace> *workspaces)
{
    if (node.type != JsonValue::Type::Object || workspaces == nullptr)
        return;
    const JsonValue *type = node.find("type");
    if (type != nullptr && type->type == JsonValue::Type::String && type->text == "workspace") {
        const JsonValue *num = node.find("num");
        if (num != nullptr && num->type == JsonValue::Type::Number) {
            const int index = num->as_int(0);
            const bool occupied = subtree_has_window(node);
            for (I3Workspace &workspace : *workspaces) {
                if (workspace.index == index)
                    workspace.occupied = occupied;
            }
        }
    }
    const char *lists[] = {"nodes", "floating_nodes"};
    for (const char *key : lists) {
        const JsonValue *list = node.find(key);
        if (list == nullptr || list->type != JsonValue::Type::Array)
            continue;
        for (const JsonValue &child : list->array)
            mark_workspace_nodes(child, workspaces);
    }
}

bool window_needs_tree(const std::string &payload)
{
    JsonValue root;
    if (!json_parse(payload, &root) || root.type != JsonValue::Type::Object)
        return false;
    const JsonValue *change = root.find("change");
    if (change == nullptr || change->type != JsonValue::Type::String)
        return false;
    return change->text == "new" || change->text == "close" || change->text == "move";
}

// A fresh workspace list starts unoccupied. Keep the previous marks until the tree reply replaces them.
void keep_occupied(const std::vector<I3Workspace> &previous, std::vector<I3Workspace> *next)
{
    if (next == nullptr)
        return;
    for (I3Workspace &workspace : *next) {
        for (const I3Workspace &prior : previous) {
            if (prior.index != workspace.index || !prior.occupied)
                continue;
            workspace.occupied = true;
            break;
        }
    }
}

bool any_occupied(const std::vector<I3Workspace> &workspaces)
{
    for (const I3Workspace &workspace : workspaces) {
        if (workspace.occupied)
            return true;
    }
    return false;
}

} // namespace

void i3_mark_occupied(const std::string &tree, std::vector<I3Workspace> *workspaces)
{
    if (workspaces == nullptr)
        return;
    JsonValue root;
    if (!json_parse(tree, &root))
        return;
    for (I3Workspace &workspace : *workspaces)
        workspace.occupied = false;
    mark_workspace_nodes(root, workspaces);
}

bool i3_parse_string_field(const std::string &payload, const char *key, std::string *value)
{
    if (key == nullptr || value == nullptr)
        return false;
    JsonValue root;
    if (!json_parse(payload, &root) || root.type != JsonValue::Type::Object)
        return false;
    const JsonValue *field = root.find(key);
    if (field == nullptr || field->type != JsonValue::Type::String)
        return false;
    *value = field->text;
    return true;
}

std::vector<I3Workspace> workspaces_by_index(std::vector<I3Workspace> workspaces)
{
    std::stable_sort(workspaces.begin(), workspaces.end(),
                     [](const I3Workspace &left, const I3Workspace &right) {
                         return left.index < right.index;
                     });
    return workspaces;
}

namespace {

bool workspace_scroll_choice(const std::vector<I3Workspace> &workspaces, int direction, I3Workspace *chosen)
{
    if (workspaces.empty() || direction == 0 || chosen == nullptr)
        return false;
    const std::vector<I3Workspace> ordered = workspaces_by_index(workspaces);
    int anchor = -1;
    for (int i = 0; i < static_cast<int>(ordered.size()); ++i) {
        if (ordered[static_cast<std::size_t>(i)].focused)
            anchor = i;
    }
    // A pinned bar's list has no focused row when the keyboard is on the other screen.
    // Step from the workspace that screen is showing.
    if (anchor < 0) {
        for (int i = 0; i < static_cast<int>(ordered.size()); ++i) {
            if (!ordered[static_cast<std::size_t>(i)].visible)
                continue;
            anchor = i;
            break;
        }
    }
    int next = 0;
    const int count = static_cast<int>(ordered.size());
    if (anchor < 0)
        next = direction > 0 ? 0 : count - 1;
    else if (direction > 0)
        next = (anchor + 1) % count;
    else
        next = (anchor - 1 + count) % count;
    *chosen = ordered[static_cast<std::size_t>(next)];
    return true;
}

} // namespace

std::string workspace_scroll_name(const std::vector<I3Workspace> &workspaces, int direction)
{
    I3Workspace chosen;
    if (!workspace_scroll_choice(workspaces, direction, &chosen))
        return {};
    return chosen.name;
}

int workspace_scroll_index(const std::vector<I3Workspace> &workspaces, int direction)
{
    I3Workspace chosen;
    if (!workspace_scroll_choice(workspaces, direction, &chosen))
        return 0;
    return chosen.index;
}

std::string workspace_command(const std::string &name)
{
    return "workspace " + quote_i3(name);
}

std::string i3_encode(std::uint32_t type, const std::string &payload)
{
    std::string out = "i3-ipc";
    append_u32(&out, static_cast<std::uint32_t>(payload.size()));
    append_u32(&out, type);
    out += payload;
    return out;
}

void I3Framer::append(const char *data, std::size_t size)
{
    if (failed_ || data == nullptr || size == 0)
        return;
    buffer_.append(data, size);
    if (buffer_.size() > 2u * 1024u * 1024u) {
        failed_ = true;
        buffer_.clear();
    }
}

bool I3Framer::next(std::uint32_t *type, std::string *payload)
{
    if (failed_ || type == nullptr || payload == nullptr)
        return false;
    constexpr std::size_t kHeader = 14;
    if (buffer_.size() < kHeader)
        return false;
    if (buffer_.compare(0, 6, "i3-ipc") != 0) {
        failed_ = true;
        buffer_.clear();
        return false;
    }
    const std::uint32_t length = read_u32(buffer_, 6);
    const std::uint32_t kind = read_u32(buffer_, 10);
    if (length > (1u << 20)) {
        failed_ = true;
        buffer_.clear();
        return false;
    }
    if (buffer_.size() < kHeader + length)
        return false;
    *type = kind;
    payload->assign(buffer_, kHeader, length);
    buffer_.erase(0, kHeader + length);
    return true;
}

bool I3Framer::failed() const
{
    return failed_;
}

bool I3Client::send_all(const std::string &bytes)
{
    if (fd_ < 0)
        return false;
    constexpr int kMaxPolls = 4;
    std::size_t sent = 0;
    int polls = 0;
    while (sent < bytes.size()) {
        const ssize_t n = ::send(fd_, bytes.data() + sent, bytes.size() - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                if (polls >= kMaxPolls)
                    return false;
                ++polls;
                pollfd wait{};
                wait.fd = fd_;
                wait.events = POLLOUT;
                const int ready = poll(&wait, 1, 50);
                if (ready <= 0 || (wait.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0)
                    return false;
                continue;
            }
            return false;
        }
        if (n == 0)
            return false;
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

bool I3Client::connect_path(const std::string &path)
{
    close();
    fullscreen_ids_.clear();
    phase_ = I3Phase::Pending;
    if (path.empty() || path.size() >= sizeof(sockaddr_un::sun_path))
        return false;
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return false;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, path.c_str(), path.size());
    if (::connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof addr) != 0) {
        ::close(fd);
        return false;
    }
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags >= 0)
        ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    fd_ = fd;
    const std::string subscribe = i3_encode(kSubscribe, i3_subscribe_payload());
    if (!send_all(subscribe) || !send_all(i3_encode(kGetWorkspaces, ""))
        || !send_all(i3_encode(kGetBindingState, ""))) {
        close();
        return false;
    }
    return true;
}

void I3Client::close()
{
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    framer_ = I3Framer();
    fullscreen_ids_.clear();
    if (ever_up_)
        phase_ = I3Phase::Down;
}

int I3Client::fd() const
{
    return fd_;
}

void I3Client::handle(std::uint32_t type, const std::string &payload)
{
    const bool event = (type & kEventBit) != 0;
    const std::uint32_t kind = type & 0x7fffffffu;
    if (event && kind == kWindowEvent) {
        const bool refresh_tree = window_needs_tree(payload);
        const bool fullscreen_changed = i3_window_fullscreen_ids(payload, &fullscreen_ids_);
        if (refresh_tree)
            send_all(i3_encode(kGetTree, ""));
        if (!fullscreen_changed)
            return;
        ++generation_;
        return;
    }
    if (!event && kind == kGetTree) {
        i3_mark_occupied(payload, &workspaces_);
        if (!ever_up_)
            return;
        phase_ = I3Phase::Up;
        ++generation_;
        return;
    }
    if (kind == kGetWorkspaces) {
        std::vector<I3Workspace> workspaces;
        if (!i3_parse_workspaces(payload, &workspaces))
            return;
        // The tree reply cannot be read in this turn. Carried marks stop the gap from painting
        // every chip empty. A list that is still all empty waits for the tree, unless that send failed.
        keep_occupied(workspaces_, &workspaces);
        const bool tree_sent = send_all(i3_encode(kGetTree, ""));
        const bool held = any_occupied(workspaces);
        workspaces_ = std::move(workspaces);
        ever_up_ = true;
        if (!tree_sent || held) {
            phase_ = I3Phase::Up;
            ++generation_;
        }
        return;
    }
    if (kind == kGetBindingState) {
        std::string mode;
        if (!i3_parse_string_field(payload, "name", &mode))
            return;
        mode_ = mode;
        ++generation_;
        return;
    }
    if (kind == kSubscribe) {
        std::string mode;
        if (!i3_parse_string_field(payload, "change", &mode))
            return;
        mode_ = mode;
        ++generation_;
        return;
    }
    if (kind == kCommand) {
        std::string change;
        if (i3_parse_string_field(payload, "change", &change))
            send_all(i3_encode(kGetWorkspaces, ""));
    }
}

void I3Client::on_readable()
{
    if (fd_ < 0)
        return;
    char buf[4096];
    while (true) {
        const ssize_t n = ::read(fd_, buf, sizeof buf);
        if (n > 0) {
            framer_.append(buf, static_cast<std::size_t>(n));
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            break;
        const bool was_up = ever_up_;
        close();
        if (was_up)
            ++generation_;
        return;
    }
    std::uint32_t type = 0;
    std::string payload;
    while (framer_.next(&type, &payload))
        handle(type, payload);
    if (framer_.failed()) {
        const bool was_up = ever_up_;
        close();
        if (was_up)
            ++generation_;
    }
}

bool I3Client::focus(const std::string &name)
{
    if (fd_ < 0 || name.empty())
        return false;
    return send_all(i3_encode(kCommand, workspace_command(name)));
}

I3Phase I3Client::phase() const
{
    return phase_;
}

const std::string &I3Client::mode() const
{
    return mode_;
}

const std::vector<I3Workspace> &I3Client::workspaces() const
{
    return workspaces_;
}

bool I3Client::fullscreen() const
{
    return !fullscreen_ids_.empty();
}

std::uint64_t I3Client::generation() const
{
    return generation_;
}

namespace {

bool instance_token(const std::string &instance)
{
    if (instance.empty() || instance.size() > 64)
        return false;
    for (unsigned char c : instance) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'
            || c == '-';
        if (!ok)
            return false;
    }
    return true;
}

bool decimal_token(const std::string &id)
{
    if (id.empty() || id.size() > 20 || id[0] == '0')
        return false;
    for (unsigned char c : id) {
        if (c < '0' || c > '9')
            return false;
    }
    return true;
}

std::string whole_number(double number)
{
    if (!std::isfinite(number) || number <= 0 || number >= 9007199254740992.0)
        return {};
    const auto value = static_cast<unsigned long long>(number);
    if (static_cast<double>(value) != number)
        return {};
    return std::to_string(value);
}

bool same_window(double number, long long window_id)
{
    if (window_id <= 0)
        return false;
    const std::string text = whole_number(number);
    return !text.empty() && text == std::to_string(static_cast<unsigned long long>(window_id));
}

bool container_for_window(const JsonValue &node, long long window_id, std::string *container)
{
    if (container == nullptr || node.type != JsonValue::Type::Object)
        return false;
    const JsonValue *window = node.find("window");
    if (window != nullptr && window->type == JsonValue::Type::Number && same_window(window->number, window_id)) {
        const JsonValue *id = node.find("id");
        if (id != nullptr && id->type == JsonValue::Type::Number) {
            const std::string text = whole_number(id->number);
            if (decimal_token(text)) {
                *container = text;
                return true;
            }
        }
    }
    const char *lists[] = {"nodes", "floating_nodes"};
    for (const char *key : lists) {
        const JsonValue *list = node.find(key);
        if (list == nullptr || list->type != JsonValue::Type::Array)
            continue;
        for (const JsonValue &child : list->array) {
            if (container_for_window(child, window_id, container))
                return true;
        }
    }
    return false;
}

int remaining_ms(std::chrono::steady_clock::time_point deadline)
{
    const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
    if (left.count() <= 0)
        return 0;
    if (left.count() > 1000)
        return 1000;
    return static_cast<int>(left.count());
}

bool send_all_fd(int fd, const std::string &bytes, std::chrono::steady_clock::time_point deadline)
{
    std::size_t sent = 0;
    while (sent < bytes.size()) {
        const int wait_ms = remaining_ms(deadline);
        if (wait_ms <= 0)
            return false;
        pollfd wait{};
        wait.fd = fd;
        wait.events = POLLOUT;
        const int ready = ::poll(&wait, 1, wait_ms);
        if (ready <= 0 || (wait.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0)
            return false;
        const ssize_t n = ::send(fd, bytes.data() + sent, bytes.size() - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return false;
        }
        if (n == 0)
            return false;
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

bool i3_ipc_call(const std::string &path, std::uint32_t type, const std::string &payload, std::string *reply)
{
    if (path.empty() || path.size() >= sizeof(sockaddr_un::sun_path))
        return false;
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return false;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, path.c_str(), path.size());
    if (::connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof addr) != 0) {
        ::close(fd);
        return false;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
    if (!send_all_fd(fd, i3_encode(type, payload), deadline)) {
        ::close(fd);
        return false;
    }
    I3Framer framer;
    while (remaining_ms(deadline) > 0) {
        pollfd wait{};
        wait.fd = fd;
        wait.events = POLLIN;
        const int ready = ::poll(&wait, 1, remaining_ms(deadline));
        if (ready <= 0 || (wait.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0)
            break;
        char buf[8192];
        const ssize_t n = ::read(fd, buf, sizeof buf);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (n == 0)
            break;
        framer.append(buf, static_cast<std::size_t>(n));
        std::uint32_t kind = 0;
        std::string body;
        if (framer.next(&kind, &body)) {
            if (reply != nullptr)
                *reply = std::move(body);
            ::close(fd);
            return !framer.failed();
        }
        if (framer.failed())
            break;
    }
    ::close(fd);
    return false;
}

bool focus_command(const std::string &path, const std::string &command)
{
    if (command.empty())
        return false;
    std::string reply;
    return i3_ipc_call(path, kCommand, command, &reply) && i3_command_succeeded(reply);
}

} // namespace

bool i3_command_succeeded(const std::string &payload)
{
    JsonValue root;
    if (!json_parse(payload, &root) || root.type != JsonValue::Type::Array || root.array.empty())
        return false;
    for (const JsonValue &item : root.array) {
        if (item.type != JsonValue::Type::Object)
            return false;
        const JsonValue *success = item.find("success");
        if (success == nullptr || success->type != JsonValue::Type::Bool || !success->boolean)
            return false;
    }
    return true;
}

std::string i3_instance_focus_command(const std::string &instance)
{
    if (!instance_token(instance))
        return {};
    return "[instance=" + quote_i3(instance) + "] focus";
}

std::string i3_container_focus_command(const std::string &container_id)
{
    if (!decimal_token(container_id))
        return {};
    return "[con_id=\"" + container_id + "\"] focus";
}

std::string i3_container_for_window(const std::string &tree, long long window_id)
{
    if (window_id <= 0)
        return {};
    JsonValue root;
    if (!json_parse(tree, &root))
        return {};
    std::string container;
    if (!container_for_window(root, window_id, &container))
        return {};
    return container;
}

bool i3_focus_instance(const std::string &socket_path, const std::string &instance)
{
    return focus_command(socket_path, i3_instance_focus_command(instance));
}

bool i3_focus_x_window(const std::string &socket_path, long long window_id)
{
    if (window_id <= 0)
        return false;
    std::string tree;
    if (!i3_ipc_call(socket_path, kGetTree, "", &tree))
        return false;
    return focus_command(socket_path, i3_container_focus_command(i3_container_for_window(tree, window_id)));
}
