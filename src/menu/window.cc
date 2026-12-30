#include "menu/window.h"

#include "menu/dismiss.h"
#include "x11/atoms.h"

#include <QGuiApplication>
#include <QHideEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QShowEvent>
#include <QWheelEvent>
#include <QtGui/qguiapplication_platform.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <xcb/xcb.h>
#include <xcb/xproto.h>

namespace {

std::string key_name(std::uint32_t keysym)
{
    switch (keysym) {
    case 0xff1b:
        return "Escape";
    case 0xff0d:
    case 0xff8d:
        return "Return";
    case 0xff08:
        return "Backspace";
    case 0xff52:
        return "Up";
    case 0xff54:
        return "Down";
    case 0xff51:
        return "Left";
    case 0xff53:
        return "Right";
    case 0xffab:
        return "+";
    case 0xffad:
        return "-";
    default:
        break;
    }
    if (keysym >= 32 && keysym <= 126)
        return std::string(1, static_cast<char>(keysym));
    return {};
}

std::string key_name(const QKeyEvent *event)
{
    if (event == nullptr)
        return {};
    switch (event->key()) {
    case Qt::Key_Escape:
        return "Escape";
    case Qt::Key_Return:
    case Qt::Key_Enter:
        return "Return";
    case Qt::Key_Backspace:
        return "Backspace";
    case Qt::Key_Up:
        return "Up";
    case Qt::Key_Down:
        return "Down";
    case Qt::Key_Left:
        return "Left";
    case Qt::Key_Right:
        return "Right";
    case Qt::Key_Plus:
        return "+";
    case Qt::Key_Minus:
        return "-";
    default:
        break;
    }
    const QString text = event->text();
    if (text.size() == 1 && text.at(0).unicode() >= 32 && text.at(0).unicode() != 127)
        return text.toUtf8().toStdString();
    return {};
}

xcb_connection_t *connection()
{
    if (qApp == nullptr)
        return nullptr;
    auto *x11 = qApp->nativeInterface<QNativeInterface::QX11Application>();
    if (x11 == nullptr)
        return nullptr;
    return x11->connection();
}

std::string key_from_press(xcb_connection_t *xcb, const xcb_key_press_event_t *key)
{
    if (xcb == nullptr || key == nullptr)
        return {};
    const xcb_setup_t *setup = xcb_get_setup(xcb);
    if (setup == nullptr || key->detail < setup->min_keycode || key->detail > setup->max_keycode)
        return {};
    const auto count = static_cast<uint8_t>(setup->max_keycode - setup->min_keycode + 1);
    xcb_get_keyboard_mapping_reply_t *reply = xcb_get_keyboard_mapping_reply(
        xcb, xcb_get_keyboard_mapping(xcb, setup->min_keycode, count), nullptr);
    if (reply == nullptr)
        return {};
    const int per = reply->keysyms_per_keycode;
    xcb_keysym_t *syms = xcb_get_keyboard_mapping_keysyms(reply);
    const int length = xcb_get_keyboard_mapping_keysyms_length(reply);
    const int index = static_cast<int>(key->detail - setup->min_keycode);
    int column = 0;
    if ((key->state & XCB_MOD_MASK_SHIFT) != 0)
        column = 1;
    if ((key->state & XCB_MOD_MASK_5) != 0)
        column += 2;
    if (per <= 0)
        column = 0;
    else if (column >= per)
        column = per - 1;
    const int at = index * per + column;
    xcb_keysym_t sym = 0;
    if (per > 0 && at >= 0 && at < length)
        sym = syms[at];
    if (sym == 0 && column != 0 && per > 0) {
        const int base = index * per;
        if (base >= 0 && base < length)
            sym = syms[base];
    }
    std::free(reply);
    if ((key->state & XCB_MOD_MASK_LOCK) != 0) {
        if (sym >= 'a' && sym <= 'z')
            sym = sym - 'a' + 'A';
        else if (sym >= 'A' && sym <= 'Z')
            sym = sym - 'A' + 'a';
    }
    return key_name(sym);
}

} // namespace

MenuWindow::MenuWindow(QWidget *parent)
    : QWidget(parent)
{
    setWindowFlag(Qt::FramelessWindowHint, true);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_ShowWithoutActivating, false);
}

MenuWindow::~MenuWindow()
{
    ungrab_pointer();
    ungrab_keyboard();
    remove_filter();
}

void MenuWindow::open_at(int origin_x, int origin_y, int area_w, int area_h, int width, int height)
{
    if (width < 48)
        width = 480;
    if (height < 48)
        height = 320;
    if (area_w < width)
        area_w = width;
    if (area_h < height)
        area_h = height;
    const int x = origin_x + (area_w - width) / 2;
    const int y = origin_y + (area_h - height) / 2;
    setFixedSize(width, height);
    move(x, y);
    // Override-redirect has to be set while the window is still unmapped.
    winId();
    apply_x11();
    sync_kind();
    show();
    raise();
    activateWindow();
    setFocus(Qt::OtherFocusReason);
    grab_keyboard();
    grab_pointer();
}

void MenuWindow::close_menu()
{
    ungrab_pointer();
    ungrab_keyboard();
    hide();
}

bool MenuWindow::mapped() const
{
    return isVisible();
}

void MenuWindow::set_frame(QImage image, bool replace, bool urgent)
{
    (void)urgent;
    if (replace && !image.isNull())
        frame_ = std::move(image);
    update();
}

void MenuWindow::set_key_handler(std::function<void(const std::string &)> fn)
{
    key_fn_ = std::move(fn);
}

void MenuWindow::set_clear(bool clear)
{
    clear_ = clear;
    setAttribute(Qt::WA_TranslucentBackground, clear);
    setAttribute(Qt::WA_NoSystemBackground, clear);
    setAutoFillBackground(!clear);
}

void MenuWindow::set_pointer_handler(std::function<void(const char *, double, double, int)> fn)
{
    pointer_fn_ = std::move(fn);
}

void MenuWindow::set_close_handler(std::function<void()> fn)
{
    close_fn_ = std::move(fn);
}

void MenuWindow::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    apply_x11();
    install_filter();
    grab_keyboard();
    grab_pointer();
    setFocus(Qt::OtherFocusReason);
}

void MenuWindow::hideEvent(QHideEvent *event)
{
    ungrab_pointer();
    ungrab_keyboard();
    remove_filter();
    QWidget::hideEvent(event);
}

void MenuWindow::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    if (clear_) {
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(rect(), Qt::transparent);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    } else {
        painter.fillRect(rect(), QColor(0x1e, 0x1e, 0x2e));
    }
    if (!frame_.isNull())
        painter.drawImage(rect(), frame_);
}

void MenuWindow::take_key(const std::string &key)
{
    if (!key.empty() && key_fn_)
        key_fn_(key);
}

void MenuWindow::keyPressEvent(QKeyEvent *event)
{
    take_key(key_name(event));
    if (event != nullptr)
        event->accept();
}

void MenuWindow::mousePressEvent(QMouseEvent *event)
{
    if (event != nullptr && pointer_fn_ && event->button() == Qt::LeftButton)
        pointer_fn_("down", event->position().x(), event->position().y(), 0);
    if (event != nullptr)
        event->accept();
}

void MenuWindow::mouseReleaseEvent(QMouseEvent *event)
{
    if (event != nullptr && pointer_fn_ && event->button() == Qt::LeftButton)
        pointer_fn_("up", event->position().x(), event->position().y(), 0);
    if (event != nullptr)
        event->accept();
}

void MenuWindow::wheelEvent(QWheelEvent *event)
{
    if (event != nullptr && pointer_fn_)
        pointer_fn_("wheel", event->position().x(), event->position().y(), event->angleDelta().y());
    if (event != nullptr)
        event->accept();
}

bool MenuWindow::nativeEventFilter(const QByteArray &eventType, void *message, qintptr *)
{
    if (eventType != "xcb_generic_event_t" || message == nullptr || !isVisible())
        return false;
    auto *event = static_cast<xcb_generic_event_t *>(message);
    const uint8_t code = event->response_type & 0x7f;
    const xcb_window_t window = static_cast<xcb_window_t>(winId());
    if (code == XCB_BUTTON_PRESS) {
        auto *button = reinterpret_cast<xcb_button_press_event_t *>(event);
        if (menu_outside_press(button->detail, button->event, window,
                               button->event_x, button->event_y, width(), height())) {
            if (close_fn_)
                close_fn_();
            return true;
        }
        if (button->event != window)
            return false;
        if (button->detail == 4 || button->detail == 5) {
            if (pointer_fn_)
                pointer_fn_("wheel", button->event_x, button->event_y, button->detail == 4 ? 120 : -120);
            return true;
        }
        return false;
    }
    if (code == XCB_MAP_NOTIFY) {
        auto *mapped = reinterpret_cast<xcb_map_notify_event_t *>(event);
        if (mapped->window == window)
            grab_keyboard();
        return false;
    }
    if (code != XCB_KEY_PRESS && code != XCB_KEY_RELEASE)
        return false;
    auto *key = reinterpret_cast<xcb_key_press_event_t *>(event);
    const bool ours = window != XCB_NONE && key->event == window;
    if (!grabbed_ && !ours)
        return false;
    if (code == XCB_KEY_PRESS)
        take_key(key_from_press(connection(), key));
    return true;
}

void MenuWindow::apply_x11()
{
    if (x11_ready_)
        return;
    xcb_connection_t *xcb = connection();
    if (xcb == nullptr)
        return;
    const xcb_window_t window = static_cast<xcb_window_t>(winId());
    if (window == XCB_NONE)
        return;
    const PopupAtoms atoms = intern_popup_atoms(xcb);
    set_override_redirect(xcb, window);
    set_surface_class(xcb, window);
    if (atoms.window_type_popup_menu != XCB_ATOM_NONE)
        set_popup_menu_type(xcb, window, atoms);
    xcb_flush(xcb);
    x11_ready_ = true;
}

void MenuWindow::sync_kind()
{
    xcb_connection_t *xcb = connection();
    if (xcb == nullptr)
        return;
    const xcb_window_t window = static_cast<xcb_window_t>(winId());
    if (window == XCB_NONE)
        return;
    const PopupAtoms atoms = intern_popup_atoms(xcb);
    if (clear_) {
        if (atoms.window_type != XCB_ATOM_NONE)
            xcb_delete_property(xcb, window, atoms.window_type);
    } else {
        set_popup_menu_type(xcb, window, atoms);
    }
    xcb_flush(xcb);
}

void MenuWindow::install_filter()
{
    if (filter_on_ || qApp == nullptr)
        return;
    qApp->installNativeEventFilter(this);
    filter_on_ = true;
}

void MenuWindow::remove_filter()
{
    if (!filter_on_ || qApp == nullptr)
        return;
    qApp->removeNativeEventFilter(this);
    filter_on_ = false;
}

void MenuWindow::grab_keyboard()
{
    xcb_connection_t *xcb = connection();
    if (xcb == nullptr || grabbed_)
        return;
    const xcb_window_t window = static_cast<xcb_window_t>(winId());
    if (window == XCB_NONE)
        return;
    // Drop a grab this client already holds, then take one for the menu.
    xcb_ungrab_keyboard(xcb, XCB_CURRENT_TIME);
    // owner_events is false so the grab window receives the keys. The bar is
    // the focused window, and a grab that reports to the owner never arrives here.
    const xcb_grab_keyboard_cookie_t cookie = xcb_grab_keyboard(
        xcb, 0, window, XCB_CURRENT_TIME, XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC);
    xcb_grab_keyboard_reply_t *reply = xcb_grab_keyboard_reply(xcb, cookie, nullptr);
    grabbed_ = reply != nullptr && reply->status == XCB_GRAB_STATUS_SUCCESS;
    if (reply != nullptr && !grabbed_)
        std::fprintf(stderr, "upquick: menu keyboard grab failed status=%u\n", reply->status);
    std::free(reply);
}

void MenuWindow::grab_pointer()
{
    xcb_connection_t *xcb = connection();
    if (xcb == nullptr || pointer_grabbed_)
        return;
    const xcb_window_t window = static_cast<xcb_window_t>(winId());
    if (window == XCB_NONE)
        return;
    // owner_events stays true so a press inside the menu still reaches the card.
    // A press outside is reported on this window with coordinates outside it.
    xcb_grab_pointer_reply_t *reply = xcb_grab_pointer_reply(
        xcb,
        xcb_grab_pointer(xcb, 1, window,
                         XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_BUTTON_RELEASE
                             | XCB_EVENT_MASK_POINTER_MOTION,
                         XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC, XCB_NONE, XCB_NONE,
                         XCB_CURRENT_TIME),
        nullptr);
    pointer_grabbed_ = reply != nullptr && reply->status == XCB_GRAB_STATUS_SUCCESS;
    std::free(reply);
    xcb_flush(xcb);
}

void MenuWindow::ungrab_pointer()
{
    if (!pointer_grabbed_)
        return;
    xcb_connection_t *xcb = connection();
    if (xcb != nullptr) {
        xcb_ungrab_pointer(xcb, XCB_CURRENT_TIME);
        xcb_flush(xcb);
    }
    pointer_grabbed_ = false;
}

void MenuWindow::ungrab_keyboard()
{
    if (!grabbed_)
        return;
    xcb_connection_t *xcb = connection();
    if (xcb != nullptr) {
        xcb_ungrab_keyboard(xcb, XCB_CURRENT_TIME);
        xcb_flush(xcb);
    }
    grabbed_ = false;
}
