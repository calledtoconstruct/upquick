#include "bar/bar.h"

#include "data/actions.h"
#include "data/theme.h"

#include <QtGui/qguiapplication_platform.h>
#include <QColor>
#include <QCursor>
#include <QFont>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QStyleHints>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPalette>
#include <QShowEvent>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <xcb/xcb.h>

namespace {

bool desk_name_char(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-';
}

constexpr int kNameCardWidth = 160;
constexpr int kNameCardHeight = 36;

class NameCard : public QWidget {
public:
    NameCard()
    {
        setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus
                       | Qt::WindowTransparentForInput);
        setAttribute(Qt::WA_ShowWithoutActivating, true);
        setAttribute(Qt::WA_QuitOnClose, false);
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setFocusPolicy(Qt::NoFocus);
        setFixedSize(kNameCardWidth, kNameCardHeight);
        hide();
    }

    void set_look(const std::string &name, const std::string &background, const std::string &foreground,
                  const std::string &font_family, int font_px)
    {
        name_ = name;
        background_ = background;
        foreground_ = foreground;
        font_family_ = font_family;
        font_px_ = font_px;
        update();
    }

    void show_at(int x, int y)
    {
        move(x, y);
        winId();
        apply_x11();
        show();
        raise();
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        apply_x11();
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), color_from(background_, QColor(0x1e, 0x1e, 0x2e)));
        QFont font(QString::fromStdString(font_family_.empty() ? kThemeFont : font_family_));
        font.setPixelSize(font_px_ > 0 ? font_px_ : kThemeFontPx);
        font.setStyleHint(QFont::Monospace);
        painter.setFont(font);
        painter.setPen(color_from(foreground_, QColor(0xcd, 0xd6, 0xf4)));
        painter.drawText(rect(), Qt::AlignCenter, QString::fromUtf8(name_.c_str()));
    }

private:
    static QColor color_from(const std::string &hex, const QColor &fallback)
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

    void apply_x11()
    {
        auto *x11 = qApp == nullptr ? nullptr : qApp->nativeInterface<QNativeInterface::QX11Application>();
        xcb_connection_t *xcb = x11 == nullptr ? nullptr : x11->connection();
        if (xcb == nullptr)
            return;
        const xcb_window_t window = static_cast<xcb_window_t>(winId());
        if (window == XCB_NONE)
            return;
        set_override_redirect(xcb, window);
        xcb_flush(xcb);
    }

    std::string name_;
    std::string background_;
    std::string foreground_;
    std::string font_family_;
    int font_px_ = kThemeFontPx;
};

int module_pixel_width(const QFontMetrics &text_fm, const QFontMetrics &icon_fm, const ModuleView &module)
{
    if (!module.background.empty()) {
        const int space = text_fm.horizontalAdvance(QStringLiteral(" "));
        return desk_chip_width(text_fm.horizontalAdvance(QString::fromUtf8(module.text.c_str())), space);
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
    setMouseTracking(true);
    setFixedHeight(kBarHeightPx);
    setAutoFillBackground(true);
    QPalette palette = this->palette();
    palette.setColor(QPalette::Window, color_from(kThemeBackground, QColor(0x1e, 0x1e, 0x2e)));
    setPalette(palette);
    gesture_timer_ = new QTimer(this);
    gesture_timer_->setSingleShot(true);
    gesture_timer_->setTimerType(Qt::PreciseTimer);
    QObject::connect(gesture_timer_, &QTimer::timeout, this, [this]() { on_gesture_timer(); });
    caret_timer_ = new QTimer(this);
    caret_timer_->setTimerType(Qt::PreciseTimer);
    QObject::connect(caret_timer_, &QTimer::timeout, this, [this]() { update(); });
}

UpQuickBar::~UpQuickBar()
{
    delete name_card_;
    name_card_ = nullptr;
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
    if (keyboard_edit_ && !row_.desk_editing)
        drop_desk_keyboard();
    apply_draft_label();
    if (row_.height > 0)
        setFixedHeight(row_.height);
    QPalette palette = this->palette();
    palette.setColor(QPalette::Window, color_from(row_.background, QColor(0x1e, 0x1e, 0x2e)));
    setPalette(palette);
    if (name_card_ != nullptr && name_card_->isVisible()) {
        static_cast<NameCard *>(name_card_)
            ->set_look(name_card_text_, row_.background, row_.foreground, row_.font_family, row_.font_px);
    }
    update();
}

void UpQuickBar::set_name_card(bool show, const std::string &name, int output_x, int output_y, int output_width,
                               int output_height)
{
    if (!show || name.empty() || output_width <= 0 || output_height <= 0) {
        if (name_card_ != nullptr)
            name_card_->hide();
        name_card_text_.clear();
        return;
    }
    if (name_card_ == nullptr)
        name_card_ = new NameCard;
    const int x = output_x + (output_width - kNameCardWidth) / 2;
    const int y = output_y + (output_height - kNameCardHeight) / 2;
    auto *card = static_cast<NameCard *>(name_card_);
    card->set_look(name, row_.background, row_.foreground, row_.font_family, row_.font_px);
    if (name_card_->isVisible() && name_card_text_ == name && name_card_x_ == x && name_card_y_ == y
        && name_card_w_ == output_width && name_card_h_ == output_height)
        return;
    name_card_text_ = name;
    name_card_x_ = x;
    name_card_y_ = y;
    name_card_w_ = output_width;
    name_card_h_ = output_height;
    card->show_at(x, y);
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
    set_name_card(false, {}, 0, 0, 0, 0);
}

void UpQuickBar::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    write_x11();
}

void UpQuickBar::sync_caret()
{
    const bool naming = keyboard_edit_ && desk_name_index_ok(selected_index_);
    if (!naming) {
        if (caret_timing_) {
            caret_timing_ = false;
            if (caret_timer_ != nullptr)
                caret_timer_->stop();
        }
        return;
    }
    if (caret_timing_)
        return;
    caret_started_ = std::chrono::steady_clock::now();
    caret_timing_ = true;
    int period = 1000;
    if (const QStyleHints *hints = QGuiApplication::styleHints()) {
        const int flash = hints->cursorFlashTime();
        if (flash != 0)
            period = flash;
    }
    caret_period_ms_ = period;
    if (caret_timer_ == nullptr || period < 2)
        return;
    const int half = period / 2;
    caret_timer_->setInterval(half < 1 ? 500 : half);
    caret_timer_->start();
}

int UpQuickBar::caret_elapsed_ms() const
{
    if (!caret_timing_)
        return 0;
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - caret_started_);
    if (elapsed.count() < 0)
        return 0;
    if (elapsed.count() > 2000000000)
        return 2000000000;
    return static_cast<int>(elapsed.count());
}

void UpQuickBar::paintEvent(QPaintEvent *)
{
    sync_caret();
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
        const bool padded = chip || module.id == "workspace" || module.id == "desk-divider";
        if (padded) {
            const int space = text_fm.horizontalAdvance(QStringLiteral(" "));
            const QString text = QString::fromUtf8(module.text.c_str());
            const int width = desk_chip_width(text_fm.horizontalAdvance(text), space);
            if (chip)
                painter.fillRect(QRect(x, 0, width, height()), color_from(module.background, accent));
            painter.setFont(text_font);
            painter.setPen(color_from(module.text_color, chip ? background : foreground));
            painter.drawText(QRect(x, 0, width, height()), Qt::AlignCenter, text);
            if (module.id == "workspace") {
                const bool naming = keyboard_edit_ && module.workspace_index == selected_index_;
                const DeskChipFrame frame = desk_chip_frame(row_.desk_editing || keyboard_edit_, naming);
                const QColor mark =
                    color_from(desk_mark_color(chip, row_.accent, row_.background), accent);
                const int text_width = text_fm.horizontalAdvance(text);
                const bool caret_on = !naming || desk_caret_visible(caret_elapsed_ms(), caret_period_ms_);
                for (const DeskPaintRect &piece : desk_chip_marks(frame, x, width, height(), text_width, caret_on)) {
                    if (piece.width > 0 && piece.height > 0)
                        painter.fillRect(QRect(piece.x, piece.y, piece.width, piece.height), mark);
                }
            } else if (module.id == "desk-divider" && keyboard_edit_
                       && module.workspace_index == selected_divider_) {
                const QColor mark = color_from(row_.accent, accent);
                for (const DeskPaintRect &piece :
                     desk_chip_marks(DeskChipFrame::Naming, x, width, height(), 0, false)) {
                    if (piece.width > 0 && piece.height > 0)
                        painter.fillRect(QRect(piece.x, piece.y, piece.width, piece.height), mark);
                }
            }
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
        if (hit.module.id == "desk-divider") {
            if (chip_.show_pending)
                focus_saved_workspace();
            if (gesture_timer_ != nullptr)
                gesture_timer_->stop();
            chip_.show_pending = false;
            chip_.active = false;
            keyboard_edit_ = true;
            select_desk_divider(hit.module.workspace_index);
            if (actions_ != nullptr)
                actions_->claim_desk_keyboard();
            grab_desk_keyboard();
            divider_armed_ = true;
            divider_press_x_ = point.x();
            divider_index_ = hit.module.workspace_index;
            grab_bar_mouse();
            actions_->close_popup();
            return;
        }
        if (hit.module.id == "workspace") {
            handle_workspace_press(hit.module, hit.rect);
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
    if (event != nullptr && keyboard_edit_) {
        if (event->key() == Qt::Key_Escape) {
            leave_desk_edit();
            return;
        }
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            DeskEnterAction action = desk_enter_action(event->isAutoRepeat());
            if (!action.save)
                return;
            DeskNameDraft draft;
            draft.station = selected_station_;
            draft.text = draft_;
            const std::string text = desk_name_enter(&draft);
            draft_ = draft.text;
            if (actions_ != nullptr && desk_name_index_ok(selected_index_))
                actions_->rename_desk(selected_index_, text);
            apply_draft_label();
            if (action.leave)
                leave_desk_edit();
            update();
            return;
        }
        if (event->key() == Qt::Key_Tab) {
            DeskTabAction action = desk_tab_action(event->isAutoRepeat());
            if (!action.save)
                return;
            DeskNameDraft draft;
            draft.station = selected_station_;
            draft.text = draft_;
            const std::string text = desk_name_enter(&draft);
            draft_ = draft.text;
            if (actions_ != nullptr && desk_name_index_ok(selected_index_))
                actions_->rename_desk(selected_index_, text);
            apply_draft_label();
            if (action.advance) {
                DeskFocus current;
                if (selected_divider_ >= 0) {
                    current.kind = DeskFocusKind::Divider;
                    current.index = selected_divider_;
                } else if (desk_name_index_ok(selected_index_)) {
                    current.kind = DeskFocusKind::Chip;
                    current.index = selected_index_;
                }
                const DeskFocus next = next_desk_focus(row_.left, current);
                if (next.kind == DeskFocusKind::Chip)
                    select_desk_station(next.index);
                else if (next.kind == DeskFocusKind::Divider)
                    select_desk_divider(next.index);
            }
            update();
            return;
        }
        if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right) {
            if (selected_divider_ >= 0)
                nudge_desk_divider(event->key() == Qt::Key_Left ? -1 : 1);
            return;
        }
        if (event->key() == Qt::Key_Backspace) {
            if (selected_divider_ < 0 && !draft_.empty())
                draft_.pop_back();
            apply_draft_label();
            update();
            return;
        }
        if (selected_divider_ >= 0)
            return;
        const QString text = event->text();
        if (text.size() == 1 && text.at(0).unicode() <= 127) {
            const auto c = static_cast<unsigned char>(text.at(0).unicode());
            if (desk_name_char(c) && draft_.size() < 24)
                draft_.push_back(static_cast<char>(c));
        }
        apply_draft_label();
        update();
        return;
    }
    if (event != nullptr && event->key() == Qt::Key_Escape && actions_ != nullptr)
        actions_->close_popup();
    else
        QWidget::keyPressEvent(event);
}

void UpQuickBar::wheelEvent(QWheelEvent *event)
{
    if (keyboard_edit_ || row_.desk_editing)
        return;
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

void UpQuickBar::grab_bar_mouse()
{
    if (mouse_held_)
        return;
    grabMouse();
    mouse_held_ = true;
}

void UpQuickBar::release_bar_mouse()
{
    if (!mouse_held_)
        return;
    releaseMouse();
    mouse_held_ = false;
}

int UpQuickBar::gesture_elapsed_ms() const
{
    const auto elapsed = std::chrono::steady_clock::now() - chip_.started;
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
    if (ms < 0)
        return 0;
    if (ms > 1000000)
        return 1000000;
    return static_cast<int>(ms);
}

void UpQuickBar::arm_gesture_timer(int ms, bool hold)
{
    timer_holds_ = hold;
    if (gesture_timer_ == nullptr)
        return;
    if (ms < 0)
        ms = 0;
    gesture_timer_->start(ms);
}

void UpQuickBar::clear_chip_gesture()
{
    if (gesture_timer_ != nullptr)
        gesture_timer_->stop();
    timer_holds_ = false;
    chip_ = ChipGesture{};
}

void UpQuickBar::focus_saved_workspace()
{
    if (actions_ == nullptr)
        return;
    actions_->focus_workspace(chip_.name, chip_.index);
}

void UpQuickBar::apply_draft_label()
{
    if (!keyboard_edit_ || !desk_name_index_ok(selected_index_))
        return;
    for (ModuleView &module : row_.left) {
        if (module.id != "workspace" || module.workspace_index != selected_index_)
            continue;
        module.text = chip_label(selected_station_, draft_);
    }
}

void UpQuickBar::select_desk_station(int index)
{
    const int station = row_.desk_editing && !row_.desk_split.empty()
        ? desk_group_number(row_.desk_mode, row_.desk_split, index)
        : desk_shown_number(row_.desk_mode, row_.desk_base, index);
    DeskNameDraft draft;
    const std::string saved = desk_name_index_ok(index) ? row_.desk_names[index] : std::string();
    desk_name_select(&draft, station, saved);
    selected_station_ = draft.station;
    selected_index_ = selected_station_ == 0 ? 0 : index;
    selected_divider_ = -1;
    draft_ = draft.text;
    apply_draft_label();
    update();
}

void UpQuickBar::select_desk_divider(int index)
{
    selected_station_ = 0;
    selected_index_ = 0;
    selected_divider_ = index;
    draft_.clear();
    update();
}

void UpQuickBar::nudge_desk_divider(int direction)
{
    const std::vector<int> counts = desk_split_from_row(row_.left);
    const int left = desk_divider_nudge(counts, selected_divider_, direction);
    if (left < 1 || selected_divider_ < 0
        || selected_divider_ >= static_cast<int>(counts.size())
        || left == counts[static_cast<std::size_t>(selected_divider_)])
        return;
    if (actions_ != nullptr)
        actions_->preview_divider(selected_divider_, left, true);
}

bool UpQuickBar::grab_desk_keyboard()
{
    if (desk_grabbed_)
        return true;
    // Qt routes keys to the grabber widget. grabKeyboard records this widget
    // even when the X grab fails, so the reply status is checked separately.
    grabKeyboard();
    xcb_connection_t *xcb = connection();
    const xcb_window_t window = static_cast<xcb_window_t>(winId());
    if (xcb == nullptr || window == XCB_NONE) {
        releaseKeyboard();
        return false;
    }
    const xcb_grab_keyboard_cookie_t cookie = xcb_grab_keyboard(
        xcb, 0, window, XCB_CURRENT_TIME, XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC);
    xcb_grab_keyboard_reply_t *reply = xcb_grab_keyboard_reply(xcb, cookie, nullptr);
    desk_grabbed_ = reply != nullptr && reply->status == XCB_GRAB_STATUS_SUCCESS;
    if (!desk_grabbed_) {
        if (!grab_failed_logged_) {
            const unsigned status = reply == nullptr ? 0xff : reply->status;
            std::fprintf(stderr, "upquick: desk keyboard grab failed status=%u\n", status);
            grab_failed_logged_ = true;
        }
        std::free(reply);
        releaseKeyboard();
        return false;
    }
    grab_failed_logged_ = false;
    std::free(reply);
    xcb_flush(xcb);
    return true;
}

void UpQuickBar::release_desk_keyboard()
{
    releaseKeyboard();
    if (!desk_grabbed_)
        return;
    xcb_connection_t *xcb = connection();
    if (xcb != nullptr) {
        xcb_ungrab_keyboard(xcb, XCB_CURRENT_TIME);
        xcb_flush(xcb);
    }
    desk_grabbed_ = false;
}

void UpQuickBar::drop_desk_keyboard()
{
    if (!keyboard_edit_ && !desk_grabbed_)
        return;
    draft_.clear();
    selected_station_ = 0;
    selected_index_ = 0;
    selected_divider_ = -1;
    keyboard_edit_ = false;
    release_desk_keyboard();
    apply_draft_label();
    update();
}

void UpQuickBar::retry_desk_keyboard()
{
    if (keyboard_edit_ && !desk_grabbed_)
        grab_desk_keyboard();
}

void UpQuickBar::open_desk_edit()
{
    if (gesture_timer_ != nullptr)
        gesture_timer_->stop();
    timer_holds_ = false;
    chip_.show_pending = false;
    chip_.suppress_show = true;
    chip_.active = false;
    keyboard_edit_ = true;
    select_desk_station(chip_.index);
    grab_desk_keyboard();
    if (actions_ != nullptr)
        actions_->begin_desk_edit();
}

void UpQuickBar::leave_desk_edit()
{
    draft_.clear();
    selected_station_ = 0;
    selected_index_ = 0;
    selected_divider_ = -1;
    keyboard_edit_ = false;
    divider_armed_ = false;
    divider_drag_ = false;
    chip_.suppress_show = false;
    clear_chip_gesture();
    release_bar_mouse();
    release_desk_keyboard();
    if (actions_ != nullptr) {
        actions_->end_desk_edit();
        actions_->close_popup();
    }
    update();
}

void UpQuickBar::toggle_desk_edit(int index)
{
    if (keyboard_edit_ || row_.desk_editing) {
        leave_desk_edit();
        return;
    }
    if (gesture_timer_ != nullptr)
        gesture_timer_->stop();
    timer_holds_ = false;
    chip_.show_pending = false;
    chip_.suppress_show = true;
    chip_.active = false;
    keyboard_edit_ = true;
    if (desk_name_index_ok(index))
        select_desk_station(index);
    grab_desk_keyboard();
    if (actions_ != nullptr)
        actions_->begin_desk_edit();
}

void UpQuickBar::begin_chip_press(const ModuleView &module, const QRect &rect)
{
    chip_.active = true;
    chip_.pressed = true;
    chip_.moved = false;
    chip_.show_pending = false;
    chip_.suppress_show = false;
    chip_.presses = 1;
    chip_.index = module.workspace_index;
    chip_.name = module.workspace_name;
    chip_.rect = rect;
    chip_.started = std::chrono::steady_clock::now();
    setMouseTracking(true);
    grab_bar_mouse();
    arm_gesture_timer(500, true);
}

void UpQuickBar::handle_workspace_press(const ModuleView &module, const QRect &rect)
{
    const bool editing = keyboard_edit_ || row_.desk_editing;
    bool gesture = false;
    if (chip_.active && !chip_.pressed) {
        const bool same = module.workspace_index == chip_.index;
        gesture = gesture_enters_edit(chip_.presses + 1, gesture_elapsed_ms(), chip_.moved, same);
    }
    const WorkspacePress decision = workspace_press_result(editing, gesture);
    if (decision == WorkspacePress::Edit) {
        chip_.index = module.workspace_index;
        chip_.name = module.workspace_name;
        chip_.rect = rect;
        chip_.suppress_show = true;
        chip_.pressed = true;
        chip_.presses = 2;
        grab_bar_mouse();
        open_desk_edit();
        return;
    }
    if (decision == WorkspacePress::Naming) {
        if (gesture_timer_ != nullptr)
            gesture_timer_->stop();
        chip_.show_pending = false;
        chip_.active = false;
        keyboard_edit_ = true;
        select_desk_station(module.workspace_index);
        if (actions_ != nullptr)
            actions_->claim_desk_keyboard();
        grab_desk_keyboard();
        return;
    }
    if (chip_.show_pending)
        focus_saved_workspace();
    begin_chip_press(module, rect);
}

void UpQuickBar::on_gesture_timer()
{
    const bool hold = timer_holds_;
    timer_holds_ = false;
    if (hold) {
        if (!chip_.pressed || keyboard_edit_ || chip_.suppress_show || chip_.moved)
            return;
        if (!chip_.rect.contains(mapFromGlobal(QCursor::pos()))) {
            chip_.moved = true;
            return;
        }
        int elapsed = gesture_elapsed_ms();
        if (elapsed < 500)
            elapsed = 500;
        if (workspace_press_result(keyboard_edit_ || row_.desk_editing,
                                   gesture_enters_edit(1, elapsed, false, true))
            == WorkspacePress::Edit)
            open_desk_edit();
        return;
    }
    if (!chip_.show_pending || keyboard_edit_ || chip_.suppress_show || row_.desk_editing)
        return;
    focus_saved_workspace();
    clear_chip_gesture();
}

int UpQuickBar::divider_left_at(const QPoint &point) const
{
    const int count = static_cast<int>(divider_chips_.size());
    if (count < 2)
        return divider_left_;
    int left = 0;
    for (const QRect &rect : divider_chips_) {
        if (point.x() >= rect.center().x())
            ++left;
    }
    if (left < 1)
        left = 1;
    if (left > count - 1)
        left = count - 1;
    return left;
}

void UpQuickBar::update_divider_drag(const QPoint &point, bool commit)
{
    const int left = divider_left_at(point);
    if (!commit && left == divider_left_)
        return;
    divider_left_ = left;
    if (actions_ != nullptr)
        actions_->preview_divider(divider_index_, divider_left_, commit);
    if (commit)
        divider_drag_ = false;
}

void UpQuickBar::begin_divider_drag(int index)
{
    int at = -1;
    for (int i = 0; i < static_cast<int>(hits_.size()); ++i) {
        if (hits_[static_cast<std::size_t>(i)].module.id == "desk-divider"
            && hits_[static_cast<std::size_t>(i)].module.workspace_index == index) {
            at = i;
            break;
        }
    }
    if (at < 0)
        return;
    std::vector<QRect> left_rects;
    for (int i = at - 1; i >= 0; --i) {
        const ModuleView &module = hits_[static_cast<std::size_t>(i)].module;
        if (module.id == "desk-divider" || module.id != "workspace")
            break;
        left_rects.push_back(hits_[static_cast<std::size_t>(i)].rect);
    }
    std::reverse(left_rects.begin(), left_rects.end());
    std::vector<QRect> right_rects;
    for (int i = at + 1; i < static_cast<int>(hits_.size()); ++i) {
        const ModuleView &module = hits_[static_cast<std::size_t>(i)].module;
        if (module.id == "desk-divider" || module.id != "workspace")
            break;
        right_rects.push_back(hits_[static_cast<std::size_t>(i)].rect);
    }
    if (chip_.show_pending)
        focus_saved_workspace();
    if (gesture_timer_ != nullptr)
        gesture_timer_->stop();
    chip_.show_pending = false;
    chip_.active = false;
    chip_.pressed = false;
    divider_drag_ = true;
    divider_index_ = index;
    divider_chips_ = left_rects;
    divider_chips_.insert(divider_chips_.end(), right_rects.begin(), right_rects.end());
    divider_left_ = static_cast<int>(left_rects.size());
    if (divider_left_ < 1)
        divider_left_ = 1;
    const int pair = static_cast<int>(divider_chips_.size());
    if (pair >= 2 && divider_left_ > pair - 1)
        divider_left_ = pair - 1;
    grab_bar_mouse();
    apply_desk_pointer(QPoint());
}

void UpQuickBar::apply_desk_pointer(const QPoint &point)
{
    std::string id;
    if (!divider_drag_) {
        for (const Hit &hit : hits_) {
            if (!hit.rect.contains(point))
                continue;
            id = hit.module.id;
            break;
        }
    }
    if (desk_pointer(id, divider_drag_) == DeskPointer::Split)
        setCursor(Qt::SplitHCursor);
    else
        unsetCursor();
}

void UpQuickBar::mouseMoveEvent(QMouseEvent *event)
{
    if (event == nullptr)
        return;
    const QPoint point = event->position().toPoint();
    if (divider_armed_ && !divider_drag_) {
        const int dx = point.x() - divider_press_x_;
        if (dx <= -3 || dx >= 3)
            begin_divider_drag(divider_index_);
    }
    if (divider_drag_) {
        update_divider_drag(point, false);
        apply_desk_pointer(point);
        return;
    }
    apply_desk_pointer(point);
    if (!chip_.active)
        return;
    if (!chip_.rect.contains(point))
        chip_.moved = true;
}

void UpQuickBar::mouseReleaseEvent(QMouseEvent *event)
{
    if (event == nullptr || event->button() != Qt::LeftButton)
        return;
    const QPoint point = event->position().toPoint();
    if (divider_drag_) {
        update_divider_drag(point, true);
        divider_armed_ = false;
        release_bar_mouse();
        apply_desk_pointer(point);
        return;
    }
    if (divider_armed_) {
        divider_armed_ = false;
        release_bar_mouse();
        apply_desk_pointer(point);
        return;
    }
    if (!chip_.pressed)
        return;
    chip_.pressed = false;
    release_bar_mouse();
    if (chip_.suppress_show || keyboard_edit_ || row_.desk_editing)
        return;
    if (!chip_.active)
        return;
    if (chip_.moved) {
        clear_chip_gesture();
        return;
    }
    const int elapsed = gesture_elapsed_ms();
    if (gesture_enters_edit(1, elapsed, false, true)) {
        open_desk_edit();
        return;
    }
    if (elapsed >= 400) {
        focus_saved_workspace();
        clear_chip_gesture();
        return;
    }
    chip_.show_pending = true;
    arm_gesture_timer(400 - elapsed, false);
}

bool UpQuickBar::event(QEvent *event)
{
    if (event->type() == QEvent::Leave) {
        if (chip_.active)
            chip_.moved = true;
        if (!divider_drag_)
            unsetCursor();
    }
    const bool handled = QWidget::event(event);
    if (event->type() == QEvent::WinIdChange && have_rect_)
        write_x11();
    return handled;
}
