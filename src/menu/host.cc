#include "bar/controller.h"

#include "bar/bar.h"
#include "data/actions.h"
#include "data/json.h"
#include "js/runtime.h"
#include "lock.h"
#include "menu/catalog.h"
#include "menu/window.h"

#include <QProcess>
#include <QTimer>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace {

std::string trimmed_line(std::string text)
{
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' '))
        text.pop_back();
    return text;
}

std::string up_root_path()
{
    const char *root = std::getenv("UP_ROOT");
    if (root != nullptr && root[0] != '\0')
        return root;
    return "/usr/local/share/up";
}

} // namespace

void DockController::refresh_menu_cache()
{
    const std::string home = passwd_home();
    const char *data = std::getenv("XDG_DATA_DIRS");
    apps_cache_ = apps_json(desktop_apps(home, data == nullptr ? std::string() : std::string(data), "i3"));
    const std::string root = up_root_path();
    std::vector<std::string> themes = theme_names(root + "/configs/themes");
    if (!home.empty()) {
        const std::vector<std::string> extra = theme_names(home + "/.config/up/themes");
        for (const std::string &name : extra) {
            bool seen = false;
            for (const std::string &have : themes) {
                if (have == name)
                    seen = true;
            }
            if (!seen)
                themes.push_back(name);
        }
        std::sort(themes.begin(), themes.end());
    }
    themes_cache_ = themes_json(themes);
    std::ifstream keys(root + "/configs/keybindings.toml");
    std::string toml;
    if (keys)
        toml.assign(std::istreambuf_iterator<char>(keys), std::istreambuf_iterator<char>());
    if (toml.size() > 256 * 1024)
        toml.resize(256 * 1024);
    keys_cache_ = keys_json(key_rows(toml));
    screens_cache_ = screens_json(parse_screens(capture_stdout({"xrandr", "--query"})));
    if (apps_cache_.empty())
        apps_cache_ = "{\"apps\":[]}";
    if (themes_cache_.empty())
        themes_cache_ = "{\"themes\":[]}";
    if (keys_cache_.empty())
        keys_cache_ = "{\"keys\":[]}";
    if (screens_cache_.empty())
        screens_cache_ = "{\"outputs\":[]}";
}

void DockController::poll_signals()
{
    std::string page;
    if (upquick_take_runtime("menu", &page))
        open_page(trimmed_line(page));
    std::string body;
    if (!upquick_take_runtime("pick", &body))
        return;
    pick_rows_.clear();
    pick_title_.clear();
    std::string line;
    bool first = true;
    for (std::size_t i = 0; i <= body.size(); ++i) {
        if (i != body.size() && body[i] != '\n') {
            if (body[i] != '\r' && line.size() < 256)
                line.push_back(body[i]);
            continue;
        }
        if (first) {
            pick_title_ = line;
            first = false;
        } else if (!line.empty() && pick_rows_.size() < 256) {
            pick_rows_.push_back(line);
        }
        line.clear();
    }
    if (pick_rows_.empty()) {
        upquick_write_runtime("pick-reply", "");
        pick_waiting_ = false;
        return;
    }
    pick_waiting_ = true;
    open_page("pick");
}

void DockController::show_menu_realm(const std::string &slot)
{
    JsRealm *realm = realm_for_slot(slot);
    if (realm == nullptr || !realm->alive())
        return;
    if (surface_ != nullptr && surface_->popup_mapped())
        close_popup();
    if (!menu_slot_.empty()) {
        JsRealm *previous = realm_for_slot(menu_slot_);
        menu_slot_.clear();
        if (previous != nullptr)
            previous->destroy_card();
    }
    const JsRealm::CardOpen card = realm->begin_card();
    if (card.closed || !realm->alive()) {
        realm->destroy_card();
        if (menu_ != nullptr)
            menu_->close_menu();
        return;
    }
    if (menu_ == nullptr)
        menu_ = std::make_unique<MenuWindow>();
    menu_->set_key_handler([this](const std::string &key) { on_menu_key(key); });
    menu_->set_pointer_handler([this](const char *type, double x, double y) { on_menu_pointer(type, x, y); });
    const int width = card.width >= 48 ? static_cast<int>(card.width) : 480;
    const int height = card.height >= 48 ? static_cast<int>(card.height) : 320;
    const int area_w = width_ > 0 ? width_ : 1280;
    const int area_h = height_ > 0 ? height_ : 720;
    menu_->open_at(x_, y_, area_w, area_h, width, height);
    menu_slot_ = slot;
    realm->note_opened();
    realm->show_card();
    realm->draw_card();
}

void DockController::close_menu()
{
    if (pick_waiting_) {
        upquick_write_runtime("pick-reply", "");
        pick_waiting_ = false;
    }
    pick_rows_.clear();
    pick_title_.clear();
    if (!menu_slot_.empty()) {
        JsRealm *realm = realm_for_slot(menu_slot_);
        menu_slot_.clear();
        if (realm != nullptr)
            realm->destroy_card();
    }
    if (menu_ != nullptr)
        menu_->close_menu();
}

void DockController::open_page(const std::string &page)
{
    const std::string requested = page == "menu" ? std::string("main") : page;
    const bool tool = tool_page_name(requested);
    if (!tool && !requested.empty() && !menu_page_name(requested))
        return;
    if (pick_waiting_ && requested != "pick") {
        upquick_write_runtime("pick-reply", "");
        pick_waiting_ = false;
        pick_rows_.clear();
        pick_title_.clear();
    }
    if (tool) {
        if (menu_ != nullptr && menu_->mapped() && menu_slot_ == requested) {
            close_menu();
            return;
        }
        refresh_menu_cache();
        show_menu_realm(requested);
        return;
    }
    const std::string name = requested.empty() ? std::string("main") : requested;
    if (name != "pick") {
        pick_rows_.clear();
        pick_title_.clear();
    }
    if (menu_ != nullptr && menu_->mapped() && menu_slot_ == "menu" && menu_page_ == name && name != "pick") {
        close_menu();
        return;
    }
    menu_page_ = name;
    refresh_menu_cache();
    show_menu_realm("menu");
}

void DockController::on_menu_key(const std::string &key)
{
    JsRealm *realm = menu_slot_.empty() ? nullptr : realm_for_slot(menu_slot_);
    if (realm != nullptr)
        realm->key_card(key.c_str());
}

void DockController::on_menu_pointer(const char *type, double x, double y)
{
    JsRealm *realm = menu_slot_.empty() ? nullptr : realm_for_slot(menu_slot_);
    if (realm != nullptr)
        realm->pointer_card(type, "left", x, y, 0);
}

void DockController::on_shell_request(const std::string &action, const std::string &detail)
{
    if (bar_ == nullptr)
        return;
    QTimer::singleShot(0, static_cast<QObject *>(bar_), [this, action, detail]() {
        finish_shell_request(action, detail);
    });
}

void DockController::finish_shell_request(const std::string &action, const std::string &detail)
{
    if (action == "open-plugin") {
        open_page(detail);
        return;
    }
    if (action == "pick-choose") {
        bool found = false;
        for (const std::string &row : pick_rows_) {
            if (row == detail)
                found = true;
        }
        if (!found)
            return;
        upquick_write_runtime("pick-reply", detail + "\n");
        pick_waiting_ = false;
        close_menu();
        return;
    }
    if (action == "menu-close") {
        close_menu();
        return;
    }
    if (action == "bar-move") {
        publish();
        JsRealm *realm = realm_for_slot("bar-order");
        if (realm != nullptr && menu_slot_ == "bar-order")
            realm->draw_card();
        return;
    }
    if (menu_slot_ == "menu")
        close_menu();
}

void DockController::ensure_notify()
{
    if (notify_ != nullptr || bar_ == nullptr)
        return;
    notify_ = new QProcess(static_cast<QObject *>(bar_));
    QObject::connect(notify_, &QProcess::readyReadStandardOutput, static_cast<QObject *>(bar_), [this]() {
        read_notify();
    });
    notify_->start("dbus-monitor", {"--session", "interface=org.freedesktop.Notifications,member=Notify"});
}

void DockController::read_notify()
{
    if (notify_ == nullptr)
        return;
    notify_buf_.append(notify_->readAllStandardOutput().toStdString());
    if (notify_buf_.size() > 256 * 1024)
        notify_buf_.erase(0, notify_buf_.size() - 128 * 1024);
    for (;;) {
        const auto split = notify_buf_.find("\n\n");
        if (split == std::string::npos)
            return;
        const std::string block = notify_buf_.substr(0, split);
        notify_buf_.erase(0, split + 2);
        std::string app;
        std::string summary;
        std::string body;
        if (parse_notify_block(block, &app, &summary, &body))
            append_notification(passwd_home(), app, summary, body);
    }
}
