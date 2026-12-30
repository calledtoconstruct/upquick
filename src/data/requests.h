#pragma once

#include <string>
#include <vector>

// A plugin asks for one of these. It cannot pass a command line.
bool request_action_ok(const std::string &action);
// Empty is allowed. A detail is a short label: no slash, no leading dash, no "..".
bool request_detail_ok(const std::string &detail);
// Action-specific detail rules. pick-choose, monitor-keep, and apply-wallpaper are wider.
bool request_payload_ok(const std::string &action, const std::string &detail);

enum class RequestKind { Unknown, Spawn, Internal, Unbound };

struct ShellRequest {
    RequestKind kind = RequestKind::Unknown;
    std::vector<std::string> argv;
};

// home is the passwd home. up_root empty means /usr/local/share/up.
// data_dirs is XDG_DATA_DIRS. Empty uses /usr/local/share:/usr/share.
ShellRequest shell_request(const std::string &action, const std::string &detail, const std::string &home,
                           const std::string &up_root, const std::string &data_dirs);
// First line of $UP_ROOT/version, default /usr/local/share/up/version.
// Empty when the file is missing, unreadable, or not a short printable line.
std::string installed_up_version(const std::string &up_root);
// Writes the files a request owns. False when that write fails.
bool commit_shell_write(const std::string &action, const std::string &detail, const std::string &home);

std::string power_state_json(const std::string &home);

// Adds the saved desk mode to a screens JSON object. Missing files mean separate.
std::string attach_desk(const std::string &screens, const std::string &home);
std::string lock_state_json(const std::string &home);
std::string notifications_state_json(const std::string &home);
std::string clipboard_state_json(const std::string &home);
std::string ai_state_json(const std::string &home);

// dbus-monitor block. strings[0], strings[2], strings[3] are app, summary, body.
bool parse_notify_block(const std::string &text, std::string *app, std::string *summary, std::string *body);
bool append_notification(const std::string &home, const std::string &app, const std::string &summary,
                         const std::string &body);
