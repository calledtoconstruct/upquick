#include "bar/bar.h"

#include "data/theme.h"

#include <QtGui/qguiapplication_platform.h>
#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPalette>
#include <QShowEvent>
#include <QWheelEvent>

#include <string>

#include <xcb/xcb.h>

namespace {

int module_pixel_width(const QFontMetrics &text_fm, const QFontMetrics &icon_fm, const ModuleView &module)
{
    if (!module.background.empty()) {
        const int pad = text_fm.horizontalAdvance(QStringLiteral("  "));
        return pad * 2 + text_fm.horizontalAdvance(QString::fromUtf8(module.text.c_str()));
    }
    int width = 0;
    if (!module.icon.empty())
        width += icon_fm.horizontalAdvance(QString::fromUtf8(module.icon.c_str()));
    if (!module.text.empty())
        width += text_fm.horizontalAdvance(QString::fromUtf8(module.text.c_str()));
    return width;
}

} // namespace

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
    palette.setColor(QPalette::Window, color_from(kThemeBackground, QColor(0x1e, 0x1e, 0x2e)));
    setPalette(palette);
}

bool UpQuickBar::is_mapped() const
{
    return mapped_;
}

void UpQuickBar::set_actions(BarActions *actions)
{
    actions_ = actions;
}

void UpQuickBar::set_popup_module(const std::string &id)
{
    if (popup_module_ == id)
        return;
    popup_module_ = id;
    update();
}

std::vector<ModuleSpan> UpQuickBar::module_rects() const
{
    std::vector<ModuleSpan> spans;
    spans.reserve(hits_.size());
    for (const Hit &hit : hits_) {
        ModuleSpan span;
        span.id = hit.module.id;
        span.x = hit.rect.x();
        span.y = hit.rect.y();
        span.width = hit.rect.width();
        span.height = hit.rect.height();
        spans.push_back(span);
    }
    return spans;
}

void UpQuickBar::set_row(const BarRow &row)
{
    row_ = row;
    if (row_.height > 0)
        setFixedHeight(row_.height);
    QPalette palette = this->palette();
    palette.setColor(QPalette::Window, color_from(row_.background, QColor(0x1e, 0x1e, 0x2e)));
    setPalette(palette);
    update();
}

QColor UpQuickBar::color_from(const std::string &hex, const QColor &fallback) const
{
    if (hex.size() != 7 || hex[0] != '#')
        return fallback;
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        if (c >= 'A' && c <= 'F')
            return c - 'A' + 10;
        return -1;
    };
    int channels[3];
    for (int i = 0; i < 3; ++i) {
        const int hi = nibble(hex[static_cast<std::size_t>(1 + i * 2)]);
        const int lo = nibble(hex[static_cast<std::size_t>(2 + i * 2)]);
        if (hi < 0 || lo < 0)
            return fallback;
        channels[i] = hi * 16 + lo;
    }
    return QColor(channels[0], channels[1], channels[2]);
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

void UpQuickBar::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const QColor background = color_from(row_.background, QColor(0x1e, 0x1e, 0x2e));
    const QColor foreground = color_from(row_.foreground, QColor(0xcd, 0xd6, 0xf4));
    const QColor accent = color_from(row_.accent, QColor(0x89, 0xb4, 0xfa));
    painter.fillRect(rect(), background);
    hits_.clear();

    const int px = row_.font_px > 0 ? row_.font_px : kThemeFontPx;
    QFont text_font(QString::fromStdString(row_.font_family.empty() ? kThemeFont : row_.font_family));
    text_font.setPixelSize(px);
    text_font.setStyleHint(QFont::Monospace);
    QFont icon_font(
        QString::fromStdString(row_.icon_font_family.empty() ? kThemeIconFont : row_.icon_font_family));
    icon_font.setPixelSize(px);
    const QFontMetrics text_fm(text_font);
    const QFontMetrics icon_fm(icon_font);
    const int baseline = (height() + text_fm.ascent() - text_fm.descent()) / 2;
    const QString gap = QString::fromUtf8((" " + row_.separator + " ").c_str());
    const int gap_width = text_fm.horizontalAdvance(gap);
    const QColor gap_color = color_from(row_.separator_color, accent);

    auto draw_module = [&](int x, const ModuleView &module) -> int {
        const int start = x;
        const bool chip = !module.background.empty();
        const bool padded = chip || module.id == "workspace";
        if (padded) {
            const int pad = text_fm.horizontalAdvance(QStringLiteral("  "));
            const QString text = QString::fromUtf8(module.text.c_str());
            const int width = pad * 2 + text_fm.horizontalAdvance(text);
            if (chip)
                painter.fillRect(QRect(x, 0, width, height()), color_from(module.background, accent));
            painter.setFont(text_font);
            painter.setPen(color_from(module.text_color, chip ? background : foreground));
            painter.drawText(QRect(x, 0, width, height()), Qt::AlignCenter, text);
            hits_.push_back(Hit{QRect(start, 0, width, height()), module});
            return x + width;
        }
        int cursor = x;
        if (!module.icon.empty()) {
            painter.setFont(icon_font);
            painter.setPen(color_from(module.icon_color, accent));
            const QString icon = QString::fromUtf8(module.icon.c_str());
            painter.drawText(cursor, baseline, icon);
            cursor += icon_fm.horizontalAdvance(icon);
        }
        if (!module.text.empty()) {
            painter.setFont(text_font);
            painter.setPen(color_from(module.text_color, foreground));
            const QString text = QString::fromUtf8(module.text.c_str());
            painter.drawText(cursor, baseline, text);
            cursor += text_fm.horizontalAdvance(text);
        }
        if (cursor > start)
            hits_.push_back(Hit{QRect(start, 0, cursor - start, height()), module});
        return cursor;
    };

    int x = 4;
    for (std::size_t i = 0; i < row_.left.size(); ++i) {
        const ModuleView &module = row_.left[i];
        if (i > 0 && module.id == "workspace" && row_.left[i - 1].id == "system-menu") {
            painter.setFont(text_font);
            painter.setPen(gap_color);
            painter.drawText(x, baseline, gap);
            x += gap_width;
        } else if (module.id == "mode") {
            x += text_fm.horizontalAdvance(QStringLiteral(" "));
        }
        x = draw_module(x, module);
    }

    int right_width = 0;
    for (std::size_t i = 0; i < row_.right.size(); ++i) {
        if (i > 0)
            right_width += gap_width;
        right_width += module_pixel_width(text_fm, icon_fm, row_.right[i]);
    }
    int right = width() - 4 - right_width;
    for (std::size_t i = 0; i < row_.right.size(); ++i) {
        if (i > 0) {
            painter.setFont(text_font);
            painter.setPen(gap_color);
            painter.drawText(right, baseline, gap);
            right += gap_width;
        }
        right = draw_module(right, row_.right[i]);
    }

    if (!popup_module_.empty()) {
        for (const Hit &hit : hits_) {
            if (hit.module.id != popup_module_)
                continue;
            const int y = hit.rect.y() + hit.rect.height() - 2;
            painter.fillRect(QRect(hit.rect.x(), y, hit.rect.width(), 2), accent);
        }
    }
    if (actions_ != nullptr)
        actions_->modules_painted(module_rects());
}

void UpQuickBar::mousePressEvent(QMouseEvent *event)
{
    if (event == nullptr || event->button() != Qt::LeftButton || actions_ == nullptr)
        return;
    const QPoint point = event->position().toPoint();
    for (const Hit &hit : hits_) {
        if (!hit.rect.contains(point))
            continue;
        if (hit.module.id == "workspace") {
            actions_->focus_workspace(hit.module.workspace_name, hit.module.workspace_index);
            actions_->close_popup();
            return;
        }
        const bool loaded = actions_->slot_loaded(hit.module.id);
        const PressResult press = module_press(hit.module.id, loaded);
        if (press.kind == PressKind::Command)
            actions_->run_command(press.id);
        else if (press.kind == PressKind::Surface)
            actions_->activate_slot(press.id);
        if (press.close)
            actions_->close_popup();
        return;
    }
}

void UpQuickBar::keyPressEvent(QKeyEvent *event)
{
    if (event != nullptr && event->key() == Qt::Key_Escape && actions_ != nullptr)
        actions_->close_popup();
    else
        QWidget::keyPressEvent(event);
}

void UpQuickBar::wheelEvent(QWheelEvent *event)
{
    if (event == nullptr || actions_ == nullptr)
        return;
    int delta = event->angleDelta().y();
    if (delta == 0)
        delta = event->pixelDelta().y();
    if (delta == 0)
        return;
    const int direction = delta > 0 ? 1 : -1;
    const QPoint point = event->position().toPoint();
    for (const Hit &hit : hits_) {
        if (!hit.rect.contains(point))
            continue;
        if (hit.module.id == "workspace" || hit.module.id == "mode")
            actions_->scroll_workspace(direction);
        else if (hit.module.id == "volume")
            actions_->scroll_volume(direction);
        return;
    }
}

bool UpQuickBar::event(QEvent *event)
{
    const bool handled = QWidget::event(event);
    if (event->type() == QEvent::WinIdChange && have_rect_)
        write_x11();
    return handled;
}
