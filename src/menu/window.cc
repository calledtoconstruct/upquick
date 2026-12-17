#include "menu/window.h"

#include "x11/atoms.h"

#include <QGuiApplication>
#include <QHideEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QShowEvent>
#include <QtGui/qguiapplication_platform.h>

#include <cstdlib>

#include <xcb/xcb.h>

namespace {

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

} // namespace

MenuWindow::MenuWindow(QWidget *parent)
    : QWidget(parent)
{
    setWindowFlag(Qt::FramelessWindowHint, true);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_ShowWithoutActivating, false);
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
    show();
    raise();
    activateWindow();
    setFocus(Qt::OtherFocusReason);
}

void MenuWindow::close_menu()
{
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

void MenuWindow::set_pointer_handler(std::function<void(const char *, double, double)> fn)
{
    pointer_fn_ = std::move(fn);
}

void MenuWindow::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    apply_x11();
    grab_keyboard();
    setFocus(Qt::OtherFocusReason);
}

void MenuWindow::hideEvent(QHideEvent *event)
{
    ungrab_keyboard();
    QWidget::hideEvent(event);
}

void MenuWindow::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), QColor(0x1e, 0x1e, 0x2e));
    if (!frame_.isNull())
        painter.drawImage(rect(), frame_);
}

void MenuWindow::keyPressEvent(QKeyEvent *event)
{
    const std::string key = key_name(event);
    if (!key.empty() && key_fn_)
        key_fn_(key);
    if (event != nullptr)
        event->accept();
}

void MenuWindow::mousePressEvent(QMouseEvent *event)
{
    if (event != nullptr && pointer_fn_)
        pointer_fn_("down", event->position().x(), event->position().y());
    if (event != nullptr)
        event->accept();
}

void MenuWindow::apply_x11()
{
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
}

void MenuWindow::grab_keyboard()
{
    xcb_connection_t *xcb = connection();
    if (xcb == nullptr || grabbed_)
        return;
    const xcb_window_t window = static_cast<xcb_window_t>(winId());
    if (window == XCB_NONE)
        return;
    const xcb_grab_keyboard_cookie_t cookie = xcb_grab_keyboard(
        xcb, 1, window, XCB_CURRENT_TIME, XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC);
    xcb_grab_keyboard_reply_t *reply = xcb_grab_keyboard_reply(xcb, cookie, nullptr);
    grabbed_ = reply != nullptr && reply->status == XCB_GRAB_STATUS_SUCCESS;
    std::free(reply);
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
