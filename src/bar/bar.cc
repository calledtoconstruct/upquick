#include "bar/bar.h"

#include <QtGui/qguiapplication_platform.h>
#include <QColor>
#include <QGuiApplication>
#include <QPalette>
#include <QShowEvent>

#include <cstdio>

#include <xcb/xcb.h>

UpQuickBar::UpQuickBar()
{
    // BypassWindowManagerHint, Popup, and ToolTip set override_redirect.
    // i3 then ignores the strut. Those flags stay off.
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_X11NetWmWindowTypeDock);
    setAttribute(Qt::WA_QuitOnClose, false);
    setFocusPolicy(Qt::NoFocus);
    setFixedHeight(kBarHeightPx);
    setAutoFillBackground(true);
    QPalette palette = this->palette();
    palette.setColor(QPalette::Window, QColor(0x1c, 0x1c, 0x1c));
    setPalette(palette);
}

bool UpQuickBar::is_mapped() const
{
    return mapped_;
}

xcb_connection_t *UpQuickBar::connection() const
{
    auto *x11 = qApp->nativeInterface<QNativeInterface::QX11Application>();
    if (x11 == nullptr)
        return nullptr;
    return x11->connection();
}

void UpQuickBar::ensure_atoms()
{
    if (atoms_ready_)
        return;
    xcb_connection_t *xcb = connection();
    if (xcb == nullptr)
        return;
    atoms_ = intern_dock_atoms(xcb);
    atoms_ready_ = atoms_.window_type_dock != XCB_ATOM_NONE;
}

void UpQuickBar::write_x11()
{
    if (!have_rect_)
        return;
    xcb_connection_t *xcb = connection();
    if (xcb == nullptr)
        return;
    ensure_atoms();
    const xcb_window_t window = static_cast<xcb_window_t>(winId());
    if (window == XCB_NONE)
        return;
    if (!isVisible())
        clear_override_redirect(xcb, window);
    set_wm_class(xcb, window);
    set_dock_type(xcb, window, atoms_);
    configure_dock_window(xcb, window, geometry_);
    set_strut(xcb, window, atoms_, strut_);
    xcb_flush(xcb);
}

bool UpQuickBar::place_on(int output_x, int output_y, int output_width)
{
    if (output_width <= 0)
        return false;
    const StrutPartial strut = strut_partial(output_x, output_y, output_width);
    if (!strut_is_one_edge(strut))
        return false;
    geometry_ = dock_geometry(output_x, output_y, output_width);
    strut_ = strut;
    have_rect_ = true;
    setFixedSize(geometry_.width, geometry_.height);
    move(geometry_.x, geometry_.y);
    winId();
    write_x11();
    if (!mapped_)
        show();
    write_x11();
    mapped_ = true;
    return true;
}

void UpQuickBar::unmap_dock()
{
    if (!mapped_ && !isVisible())
        return;
    xcb_connection_t *xcb = connection();
    if (xcb != nullptr && atoms_ready_ && winId() != 0) {
        delete_strut(xcb, static_cast<xcb_window_t>(winId()), atoms_);
        xcb_flush(xcb);
    }
    hide();
    mapped_ = false;
}

void UpQuickBar::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    write_x11();
}

bool UpQuickBar::event(QEvent *event)
{
    const bool handled = QWidget::event(event);
    if (event->type() == QEvent::WinIdChange && have_rect_)
        write_x11();
    return handled;
}
