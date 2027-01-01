#include "bar/controller.h"

#include "bar/bar.h"
#include "data/actions.h"
#include "data/json.h"
#include "data/requests.h"
#include "data/theme.h"
#include "js/runtime.h"
#include "lock.h"
#include "menu/arc.h"
#include "menu/background.h"
#include "menu/catalog.h"
#include "menu/window.h"

#include <QColor>
#include <QImage>
#include <QPainter>
#include <QPen>
#include <QProcess>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <unistd.h>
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

bool file_readable(const std::string &path)
{
    return !path.empty() && access(path.c_str(), R_OK) == 0;
}

std::string base_name(const std::string &path)
{
    const auto slash = path.rfind('/');
    if (slash == std::string::npos)
        return path;
    return path.substr(slash + 1);
}

QImage cover_image(const QImage &source, int width, int height)
{
    if (source.isNull() || width < 1 || height < 1)
        return {};
    const QImage scaled = source.scaled(width, height, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    const int x = std::max(0, (scaled.width() - width) / 2);
    const int y = std::max(0, (scaled.height() - height) / 2);
    return scaled.copy(x, y, std::min(width, scaled.width() - x), std::min(height, scaled.height() - y));
}

}

void DockController::refresh_screens()
{
    std::string json = screens_json(parse_screens(capture_stdout({"xrandr", "--query"})));
    if (json.empty())
        json = "{\"outputs\":[]}";
    screens_cache_ = attach_desk(json, passwd_home());
    screens_sampled_ = true;
}

void DockController::sample_bluetooth()
{
    const bool shared = upquick_runtime_present("bluetooth");
    if (!bluetooth_sample_now(primary_held_, false, shared)) {
        std::string body;
        if (upquick_peek_runtime("bluetooth", &body) && !body.empty()) {
            bluetooth_cache_ = body;
            publish();
        }
        return;
    }
    if (open_slot_ == "bluetooth" || menu_slot_ == "bluetooth") {
        refresh_bluetooth();
        publish();
        JsRealm *realm = realm_for_slot("bluetooth");
        if (realm != nullptr) {
            realm->show_card();
            realm->draw_card();
        }
        return;
    }
    bluetooth_cache_ = bluetooth_json(capture_stdout({"bluetoothctl", "show"}), "", "");
    if (bluetooth_cache_.empty())
        bluetooth_cache_ = "{\"available\":false,\"powered\":false,\"devices\":[]}";
    upquick_write_runtime("bluetooth", bluetooth_cache_);
    publish();
}

void DockController::refresh_bluetooth()
{
    const std::vector<std::string> got = capture_stdout_all({{"bluetoothctl", "show"},
                                                             {"bluetoothctl", "devices", "Paired"},
                                                             {"bluetoothctl", "devices", "Connected"}});
    const std::string show = got.size() > 0 ? got[0] : std::string();
    const std::string paired = got.size() > 1 ? got[1] : std::string();
    const std::string connected = got.size() > 2 ? got[2] : std::string();
    bluetooth_cache_ = bluetooth_json(show, paired, connected);
    if (bluetooth_cache_.empty())
        bluetooth_cache_ = "{\"available\":false,\"powered\":false,\"devices\":[]}";
    upquick_write_runtime("bluetooth", bluetooth_cache_);
}

void DockController::refresh_menu_cache()
{
    const std::string home = passwd_home();
    const char *data = std::getenv("XDG_DATA_DIRS");
    static MenuCatalogCache lists;
    apps_cache_ = cached_apps_json(home, data == nullptr ? std::string() : std::string(data), "i3", &lists);
    const std::string root = up_root_path();
    const std::string user_themes = home.empty() ? std::string() : home + "/.config/up/themes";
    themes_cache_ = cached_themes_json(root + "/configs/themes", user_themes, &lists);
    const std::string key_overrides = home.empty() ? std::string() : home + "/.config/up/keybindings-overrides.toml";
    keys_cache_ = cached_keys_json(root + "/configs/keybindings.toml", key_overrides, &lists);
    refresh_screens();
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
    hold_primary_lock();
    std::string focused_output;
    for (const I3Workspace &workspace : i3_snapshot_.workspaces) {
        if (workspace.focused)
            focused_output = workspace.output;
    }
    if (!bar_takes_session_signal(pin_, focused_output, primary_held_))
        return;
    std::string page;
    if (upquick_take_runtime("menu", &page))
        open_page(trimmed_line(page));
    std::string desk_edit;
    if (upquick_take_runtime("desk-edit", &desk_edit) && bar_ != nullptr)
        bar_->toggle_desk_edit(desk_showing_index(pin_, i3_snapshot_.workspaces));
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
    if (background_open_)
        close_menu();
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
        if (open_slot_ != "monitors")
            release_displays_sheet();
        return;
    }
    if (menu_ == nullptr)
        menu_ = std::make_unique<MenuWindow>();
    menu_->set_key_handler([this](const std::string &key) { on_menu_key(key); });
    menu_->set_pointer_handler([this](const char *type, double x, double y, int delta) {
        on_menu_pointer(type, x, y, delta);
    });
    menu_->set_close_handler([this]() { close_menu(); });
    const int width = card.width >= 48 ? static_cast<int>(card.width) : 480;
    const int height = card.height >= 48 ? static_cast<int>(card.height) : 320;
    const int area_w = width_ > 0 ? width_ : 1280;
    const int area_h = height_ > 0 ? height_ : 720;
    menu_->open_at(x_, y_, area_w, area_h, width, height);
    menu_slot_ = slot;
    realm->note_opened();
    realm->show_card();
    realm->draw_card();
    if (slot == "monitors")
        claim_displays_sheet();
    else if (open_slot_ != "monitors")
        release_displays_sheet();
}

void DockController::close_menu()
{
    background_open_ = false;
    background_index_ = 0;
    backgrounds_.clear();
    background_cards_.clear();
    background_frame_ = QImage();
    if (menu_ != nullptr)
        menu_->set_clear(false);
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
    if (open_slot_ != "monitors")
        release_displays_sheet();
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
        if (requested == "bluetooth")
            refresh_bluetooth();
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
    if (background_open_) {
        if (key == "Escape")
            close_menu();
        else if (key == "Up" || key == "-")
            nudge_background(-1);
        else if (key == "Down" || key == "+")
            nudge_background(1);
        else if (key == "Return")
            apply_background();
        return;
    }
    JsRealm *realm = menu_slot_.empty() ? nullptr : realm_for_slot(menu_slot_);
    if (realm != nullptr)
        realm->key_card(key.c_str());
}

void DockController::on_menu_pointer(const char *type, double x, double y, int delta)
{
    if (background_open_) {
        if (type != nullptr && std::strcmp(type, "wheel") == 0) {
            if (delta < 0)
                nudge_background(1);
            else if (delta > 0)
                nudge_background(-1);
            return;
        }
        if (type == nullptr || std::strcmp(type, "down") != 0)
            return;
        const int hit = arc_card_at(background_cards_, x, y);
        if (hit < 0 || hit == background_index_) {
            if (hit == background_index_)
                apply_background();
            return;
        }
        background_index_ = hit;
        const int area_w = width_ > 0 ? width_ : 1280;
        const int area_h = height_ > 0 ? height_ : 720;
        render_backgrounds(area_w, area_h);
        return;
    }
    JsRealm *realm = menu_slot_.empty() ? nullptr : realm_for_slot(menu_slot_);
    if (realm != nullptr)
        realm->pointer_card(type, "left", x, y, delta);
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
    if (action == "choose-wallpaper") {
        open_background_chooser();
        return;
    }
    if (action == "bluetooth-power" || action == "bluetooth-connect" || action == "bluetooth-disconnect") {
        await_command_refresh(action, 15000);
        return;
    }
    if (action == "monitor-keep" || action == "monitor-place" || action == "monitor-enable"
        || action == "monitor-revert" || action == "monitor-role" || action == "display-scale"
        || action == "workspace-mode" || action == "night-light") {
        await_command_refresh(action, 15000);
        return;
    }
    if (action == "set-power-profile") {
        await_command_refresh(action, 5000);
        return;
    }
    if (action == "open-plugin" || action == "bluetooth") {
        open_page(action == "bluetooth" ? std::string("bluetooth") : detail);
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

void DockController::await_command_refresh(const std::string &action, int budget_ms)
{
    pending_refresh_ = action;
    pending_refresh_ms_ = budget_ms;
    poll_command_refresh();
}

void DockController::poll_command_refresh()
{
    if (pending_refresh_.empty() || bar_ == nullptr)
        return;
    actions_.reap();
    if (actions_.last_spawn_running() && pending_refresh_ms_ > 0) {
        pending_refresh_ms_ -= 50;
        QTimer::singleShot(50, static_cast<QObject *>(bar_), [this]() { poll_command_refresh(); });
        return;
    }
    finish_command_refresh();
}

void DockController::finish_command_refresh()
{
    const std::string action = pending_refresh_;
    pending_refresh_.clear();
    pending_refresh_ms_ = 0;
    if (action == "bluetooth-power" || action == "bluetooth-connect" || action == "bluetooth-disconnect") {
        refresh_bluetooth();
        JsRealm *realm = realm_for_slot("bluetooth");
        if (realm != nullptr && (open_slot_ == "bluetooth" || menu_slot_ == "bluetooth")) {
            realm->show_card();
            realm->draw_card();
        }
        return;
    }
    if (action == "set-power-profile") {
        publish();
        JsRealm *realm = realm_for_slot("power");
        if (realm != nullptr && (open_slot_ == "power" || menu_slot_ == "power")) {
            realm->show_card();
            realm->draw_card();
        }
        return;
    }
    refresh_screens();
    publish();
    JsRealm *realm = realm_for_slot("monitors");
    if (realm != nullptr && (open_slot_ == "monitors" || menu_slot_ == "monitors")) {
        realm->show_card();
        realm->draw_card();
    }
}

void DockController::ensure_notify()
{
    if (bar_ == nullptr)
        return;
    if (notify_ == nullptr) {
        notify_ = new QProcess(static_cast<QObject *>(bar_));
        QObject::connect(notify_, &QProcess::readyReadStandardOutput, static_cast<QObject *>(bar_), [this]() {
            read_notify();
        });
        QObject::connect(notify_, &QProcess::finished, static_cast<QObject *>(bar_), [this]() {
            if (notify_ != nullptr)
                notify_->start("dbus-monitor",
                               {"--session", "interface=org.freedesktop.Notifications,member=Notify"});
        });
    }
    if (notify_->state() == QProcess::NotRunning)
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

int DockController::current_background_index() const
{
    const std::string home = passwd_home();
    if (home.empty())
        return 0;
    std::ifstream in(home + "/.config/up-background");
    std::string path;
    if (!std::getline(in, path))
        return 0;
    while (!path.empty() && (path.back() == '\r' || path.back() == ' '))
        path.pop_back();
    for (int i = 0; i < static_cast<int>(backgrounds_.size()); ++i) {
        if (backgrounds_[static_cast<std::size_t>(i)].path == path)
            return i;
    }
    return 0;
}

void DockController::render_backgrounds(int width, int height)
{
    if (width < 2)
        width = 1280;
    if (height < 2)
        height = 720;
    background_cards_ = place_background_arc(width, height, static_cast<int>(backgrounds_.size()), background_index_);
    QImage frame(width, height, QImage::Format_ARGB32_Premultiplied);
    frame.fill(Qt::transparent);
    QPainter painter(&frame);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    std::vector<int> order(background_cards_.size());
    for (int i = 0; i < static_cast<int>(order.size()); ++i)
        order[static_cast<std::size_t>(i)] = i;
    std::sort(order.begin(), order.end(), [this](int a, int b) {
        return background_cards_[static_cast<std::size_t>(a)].rank < background_cards_[static_cast<std::size_t>(b)].rank;
    });
    const std::string accent_text = theme_.accent.empty() ? std::string(kThemeAccent) : theme_.accent;
    QColor accent(QString::fromStdString(accent_text));
    if (!accent.isValid())
        accent = QColor(kThemeAccent);
    for (int at : order) {
        const ArcCard &card = background_cards_[static_cast<std::size_t>(at)];
        if (card.index < 0 || card.index >= static_cast<int>(backgrounds_.size()))
            continue;
        const int w = std::max(1, static_cast<int>(std::lround(card.w)));
        const int h = std::max(1, static_cast<int>(std::lround(card.h)));
        const QImage covered = cover_image(backgrounds_[static_cast<std::size_t>(card.index)].image, w, h);
        const QRectF dest(card.x, card.y, card.w, card.h);
        if (!covered.isNull())
            painter.drawImage(dest, covered);
        if (card.index == background_index_) {
            painter.setPen(QPen(accent, 3));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(dest.adjusted(1.5, 1.5, -1.5, -1.5));
        }
    }
    painter.end();
    background_frame_ = std::move(frame);
    if (menu_ != nullptr && background_open_)
        menu_->set_frame(background_frame_, true, false);
}

void DockController::nudge_background(int direction)
{
    if (!background_open_ || backgrounds_.empty() || direction == 0)
        return;
    const int next = background_index_ + direction;
    if (next < 0 || next >= static_cast<int>(backgrounds_.size()))
        return;
    background_index_ = next;
    const int area_w = width_ > 0 ? width_ : 1280;
    const int area_h = height_ > 0 ? height_ : 720;
    render_backgrounds(area_w, area_h);
}

void DockController::apply_background()
{
    if (!background_open_ || background_index_ < 0 || background_index_ >= static_cast<int>(backgrounds_.size()))
        return;
    const std::string name = backgrounds_[static_cast<std::size_t>(background_index_)].path;
    const char *data = std::getenv("XDG_DATA_DIRS");
    const ShellRequest request = shell_request(
        "apply-wallpaper", name, passwd_home(), up_root_path(), data == nullptr ? std::string() : std::string(data));
    actions_.request(request);
    close_menu();
}

void DockController::open_background_chooser()
{
    std::string bin = up_root_path() + "/bin/up-select-desktop-image";
    if (!file_readable(bin))
        bin = "up-select-desktop-image";
    const std::string text = capture_stdout({bin, "--list"});
    std::vector<BackgroundShot> images;
    std::string line;
    for (std::size_t i = 0; i <= text.size(); ++i) {
        if (i != text.size() && text[i] != '\n') {
            if (text[i] != '\r' && line.size() < 4096)
                line.push_back(text[i]);
            continue;
        }
        while (!line.empty() && (line.back() == ' ' || line.back() == '\r'))
            line.pop_back();
        const std::string name = base_name(line);
        if (!line.empty() && line[0] == '/' && file_readable(line) && name != "." && name != ".."
            && images.size() < 64) {
            QImage image = load_background_file(QString::fromStdString(line));
            if (!image.isNull())
                images.push_back(BackgroundShot{line, name, std::move(image)});
        }
        line.clear();
    }
    if (images.empty())
        return;
    close_menu();
    backgrounds_ = std::move(images);
    background_index_ = current_background_index();
    background_open_ = true;
    if (menu_ == nullptr)
        menu_ = std::make_unique<MenuWindow>();
    menu_->set_clear(true);
    menu_->set_key_handler([this](const std::string &key) { on_menu_key(key); });
    menu_->set_pointer_handler([this](const char *type, double x, double y, int delta) {
        on_menu_pointer(type, x, y, delta);
    });
    menu_->set_close_handler([this]() { close_menu(); });
    const int area_w = width_ > 0 ? width_ : 1280;
    const int area_h = height_ > 0 ? height_ : 720;
    render_backgrounds(area_w, area_h);
    menu_->open_at(x_, y_, area_w, area_h, area_w, area_h);
}
