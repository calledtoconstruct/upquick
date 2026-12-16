#include "surface/surface.h"

#include "x11/outputs.h"

#include <QtGui/qguiapplication_platform.h>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QShowEvent>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace {

constexpr xcb_keysym_t kEscapeKeysym = 0xff1b;

QColor color_from(const std::string &hex, const QColor &fallback)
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

} // namespace

UpQuickSurface::UpQuickSurface(QWidget *parent)
    : QWidget(parent)
{
    // Popup, ToolTip, and BypassWindowManagerHint would set override-redirect inside Qt
    // and are refused. The shell sets that bit itself, and does not use Qt::Popup.
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setAttribute(Qt::WA_QuitOnClose, false);
    setFocusPolicy(Qt::NoFocus);
    setAutoFillBackground(false);

    timer_ = new QTimer(this);
    timer_->setTimerType(Qt::PreciseTimer);
    timer_->setInterval(kTickMs);
    QObject::connect(timer_, &QTimer::timeout, this, [this]() { on_tick(); });

    if (qApp != nullptr) {
        qApp->installNativeEventFilter(this);
        filter_on_ = true;
    }
    hide();
}

UpQuickSurface::~UpQuickSurface()
{
    host_ = nullptr;
    release_grabs();
    if (filter_on_ && qApp != nullptr)
        qApp->removeNativeEventFilter(this);
    filter_on_ = false;
}

void UpQuickSurface::set_host(PopupHost *host)
{
    host_ = host;
}

void UpQuickSurface::set_place(const PopupPlace &place)
{
    place_ = place;
}

void UpQuickSurface::set_bar_window(xcb_window_t window)
{
    bar_window_ = window;
}

void UpQuickSurface::set_theme(const std::string &background, const std::string &accent)
{
    const QColor next_background = color_from(background, background_);
    const QColor next_accent = color_from(accent, accent_);
    if (next_background == background_ && next_accent == accent_)
        return;
    background_ = next_background;
    accent_ = next_accent;
    if (widget_mapped_)
        update();
}

void UpQuickSurface::set_content_fill(const std::string &hex)
{
    fill_ = color_from(hex, fill_);
    if (widget_mapped_)
        update();
}

void UpQuickSurface::set_cached_frame(QImage image, bool replace, bool urgent)
{
    if (replace && !image.isNull())
        frame_ = std::move(image);
    draw_urgent_ = urgent;
    update();
}

bool UpQuickSurface::popup_mapped() const
{
    return widget_mapped_;
}

const std::string &UpQuickSurface::owner_module() const
{
    return owner_;
}

xcb_connection_t *UpQuickSurface::connection() const
{
    if (qApp == nullptr)
        return nullptr;
    auto *x11 = qApp->nativeInterface<QNativeInterface::QX11Application>();
    if (x11 == nullptr)
        return nullptr;
    return x11->connection();
}

void UpQuickSurface::ensure_x11()
{
    winId();
    apply_x11();
}

void UpQuickSurface::apply_x11()
{
    xcb_connection_t *xcb = connection();
    if (xcb == nullptr)
        return;
    const xcb_window_t window = static_cast<xcb_window_t>(winId());
    if (window == XCB_NONE)
        return;
    if (!atoms_ready_) {
        atoms_ = intern_popup_atoms(xcb);
        atoms_ready_ = atoms_.window_type_popup_menu != XCB_ATOM_NONE;
    }
    // Qt's flag changes append _NET_WM_WINDOW_TYPE_NORMAL. Replace the whole list.
    set_override_redirect(xcb, window);
    set_surface_class(xcb, window);
    if (atoms_ready_)
        set_popup_menu_type(xcb, window, atoms_);
    xcb_flush(xcb);
}

const ModuleSpan *UpQuickSurface::find_module(const std::string &id) const
{
    for (const ModuleSpan &module : place_.modules) {
        if (module.id == id)
            return &module;
    }
    return nullptr;
}

SurfaceGrant UpQuickSurface::make_box(const ModuleSpan &module, double width, double height,
                                      MotionBox *box) const
{
    SurfaceGrant grant;
    const ContentGrant content = clamp_content(width, height, place_.output_width, place_.output_height);
    if (content.range_error) {
        grant.result = SurfaceResult::Range;
        return grant;
    }
    const Outer outer = outer_for_content(content.width, content.height);
    if (box != nullptr) {
        box->x = popup_x(place_.output_x, place_.output_width, module.x, module.width, outer.width);
        box->y = popup_y(place_.output_y);
        box->width = outer.width;
        box->height = outer.height;
    }
    grant.result = SurfaceResult::Ok;
    grant.width = content.width;
    grant.height = content.height;
    grant.clamped = content.clamped;
    grant.scale = content.scale;
    return grant;
}

int UpQuickSurface::elapsed_now() const
{
    if (!clock_.isValid())
        return 0;
    const qint64 ms = clock_.elapsed();
    if (ms <= 0)
        return 0;
    if (ms > 1000000)
        return 1000000;
    return static_cast<int>(ms);
}

void UpQuickSurface::catch_up()
{
    if (motion_.has_pending() || !motion_.running())
        return;
    // Do not sample here. frame() would settle the phase before commit reads it.
    motion_.note_elapsed(elapsed_now());
}

void UpQuickSurface::schedule()
{
    if (present_queued_)
        return;
    present_queued_ = true;
    const int epoch = epoch_;
    QTimer::singleShot(0, this, [this, epoch]() {
        if (epoch != epoch_) {
            present_queued_ = false;
            return;
        }
        present();
    });
}

SurfaceGrant UpQuickSurface::open_module(const std::string &module_id, double width, double height)
{
    const ModuleSpan *module = find_module(module_id);
    if (module == nullptr) {
        SurfaceGrant grant;
        grant.result = SurfaceResult::NoAnchor;
        return grant;
    }
    MotionBox box;
    const SurfaceGrant grant = make_box(*module, width, height, &box);
    if (grant.result != SurfaceResult::Ok)
        return grant;
    queued_owner_ = module_id;
    anchor_id_ = module_id;
    catch_up();
    motion_.queue_open(box);
    schedule();
    return grant;
}

SurfaceGrant UpQuickSurface::request_size(double width, double height)
{
    const std::string id = anchor_id_.empty() ? owner_ : anchor_id_;
    if (id.empty()) {
        SurfaceGrant grant;
        grant.result = SurfaceResult::Closed;
        return grant;
    }
    const ModuleSpan *module = find_module(id);
    if (module == nullptr) {
        SurfaceGrant grant;
        grant.result = SurfaceResult::NoAnchor;
        return grant;
    }
    MotionBox box;
    SurfaceGrant grant = make_box(*module, width, height, &box);
    if (grant.result != SurfaceResult::Ok)
        return grant;
    catch_up();
    if (!motion_.queue_size(box)) {
        SurfaceGrant closed;
        closed.result = SurfaceResult::Closed;
        return closed;
    }
    schedule();
    return grant;
}

SurfaceGrant UpQuickSurface::handoff_module(const std::string &module_id, double width, double height)
{
    const ModuleSpan *module = find_module(module_id);
    if (module == nullptr) {
        SurfaceGrant grant;
        grant.result = SurfaceResult::NoAnchor;
        return grant;
    }
    MotionBox box;
    SurfaceGrant grant = make_box(*module, width, height, &box);
    if (grant.result != SurfaceResult::Ok)
        return grant;
    catch_up();
    const bool was_pending = motion_.has_pending();
    motion_.queue_handoff(box);
    if (!motion_.has_pending() && !was_pending) {
        SurfaceGrant closed;
        closed.result = SurfaceResult::Closed;
        return closed;
    }
    if (!motion_.has_pending()) {
        SurfaceGrant closed;
        closed.result = SurfaceResult::Closed;
        return closed;
    }
    queued_owner_ = module_id;
    anchor_id_ = module_id;
    schedule();
    return grant;
}

void UpQuickSurface::close_popup()
{
    catch_up();
    motion_.queue_close();
    schedule();
}

void UpQuickSurface::unmap_popup()
{
    ++epoch_;
    present_queued_ = false;
    motion_.force_unmap();
    owner_.clear();
    anchor_id_.clear();
    queued_owner_.clear();
    if (timer_ != nullptr)
        timer_->stop();
    follow(motion_.frame(0), false);
}

void UpQuickSurface::present()
{
    present_queued_ = false;
    const MotionIntent intent = motion_.pending_intent();
    const std::string next_owner = queued_owner_;
    const bool started = motion_.commit();
    if (intent == MotionIntent::Close)
        anchor_id_ = owner_;
    else if (started && (intent == MotionIntent::Open || intent == MotionIntent::Handoff)) {
        owner_ = next_owner;
        anchor_id_ = next_owner;
    }
    const MotionFrame frame = motion_.frame(started ? 0 : elapsed_now());
    if (!frame.mapped) {
        owner_.clear();
        anchor_id_.clear();
    }
    follow(frame, started);
}

void UpQuickSurface::on_tick()
{
    if (present_queued_)
        return;
    if (motion_.has_pending()) {
        present();
        return;
    }
    follow(motion_.frame(elapsed_now()), false);
}

void UpQuickSurface::follow(const MotionFrame &frame, bool new_motion)
{
    if (frame.mapped) {
        const int w = std::max(1, frame.box.width);
        const int h = std::max(1, frame.box.height);
        ensure_x11();
        setGeometry(frame.box.x, frame.box.y, w, h);
        if (!isVisible()) {
            apply_x11();
            show();
            apply_x11();
        }
        if (!widget_mapped_) {
            widget_mapped_ = true;
            std::fprintf(stderr, "upquick: popup map x=%d y=%d width=%d height=%d\n", frame.box.x,
                         frame.box.y, w, h);
            install_grabs();
        }
        if (motion_.running()) {
            if (new_motion || !timer_->isActive()) {
                clock_.restart();
                timer_->start();
            }
        } else if (timer_->isActive()) {
            timer_->stop();
        }
        update();
    } else {
        if (timer_->isActive())
            timer_->stop();
        clock_.invalidate();
        if (widget_mapped_ || isVisible()) {
            const int w = std::max(1, frame.box.width);
            const int h = std::max(1, frame.box.height);
            setGeometry(frame.box.x, frame.box.y, w, h);
            release_grabs();
            hide();
            if (widget_mapped_)
                std::fprintf(stderr, "upquick: popup unmap\n");
            widget_mapped_ = false;
        }
    }
    if (new_motion)
        settled_sent_ = false;
    if (frame.mapped && !motion_.running() && host_ != nullptr && !settled_sent_) {
        settled_sent_ = true;
        const int content_w = std::max(0, frame.box.width - kChromeW);
        const int content_h = std::max(0, frame.box.height - kChromeH);
        host_->popup_settled(content_w, content_h);
    }
    notify();
}

void UpQuickSurface::notify()
{
    const bool mapped = widget_mapped_;
    const std::string owner = mapped ? owner_ : std::string();
    if (host_ == nullptr || (owner == notified_owner_ && mapped == notified_mapped_))
        return;
    notified_owner_ = owner;
    notified_mapped_ = mapped;
    host_->popup_changed(owner, mapped);
}

xcb_keycode_t UpQuickSurface::lookup_escape() const
{
    xcb_connection_t *xcb = connection();
    if (xcb == nullptr)
        return 0;
    const xcb_setup_t *setup = xcb_get_setup(xcb);
    if (setup == nullptr || setup->max_keycode < setup->min_keycode)
        return 0;
    const auto count = static_cast<uint8_t>(setup->max_keycode - setup->min_keycode + 1);
    xcb_get_keyboard_mapping_reply_t *reply = xcb_get_keyboard_mapping_reply(
        xcb, xcb_get_keyboard_mapping(xcb, setup->min_keycode, count), nullptr);
    if (reply == nullptr)
        return 0;
    const int per = reply->keysyms_per_keycode;
    xcb_keysym_t *syms = xcb_get_keyboard_mapping_keysyms(reply);
    const int length = xcb_get_keyboard_mapping_keysyms_length(reply);
    xcb_keycode_t found = 0;
    for (int index = 0; index < count && found == 0; ++index) {
        for (int slot = 0; slot < per; ++slot) {
            const int at = index * per + slot;
            if (at < 0 || at >= length)
                break;
            if (syms[at] == kEscapeKeysym) {
                found = static_cast<xcb_keycode_t>(setup->min_keycode + index);
                break;
            }
        }
    }
    std::free(reply);
    return found;
}

void UpQuickSurface::install_grabs()
{
    if (grabs_on_)
        return;
    xcb_connection_t *xcb = connection();
    const xcb_window_t window = static_cast<xcb_window_t>(winId());
    if (xcb == nullptr || window == XCB_NONE)
        return;
    root_ = root_window(xcb, screen_number_from_display(std::getenv("DISPLAY")));
    // Drop a keyboard grab if Qt installed one. This is not XGrabKeyboard.
    xcb_ungrab_keyboard(xcb, XCB_CURRENT_TIME);

    xcb_grab_pointer_reply_t *pointer = xcb_grab_pointer_reply(
        xcb,
        xcb_grab_pointer(xcb, 1, window,
                         XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_BUTTON_RELEASE
                             | XCB_EVENT_MASK_BUTTON_1_MOTION,
                         XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC, XCB_NONE, XCB_NONE,
                         XCB_CURRENT_TIME),
        nullptr);
    pointer_armed_ = pointer != nullptr && pointer->status == XCB_GRAB_STATUS_SUCCESS;
    std::free(pointer);

    escape_code_ = lookup_escape();
    escape_armed_ = false;
    if (escape_code_ != 0 && root_ != XCB_NONE) {
        xcb_generic_error_t *error = xcb_request_check(
            xcb, xcb_grab_key_checked(xcb, 0, root_, XCB_MOD_MASK_ANY, escape_code_,
                                      XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC));
        if (error == nullptr)
            escape_armed_ = true;
        else
            std::free(error);
    }
    grabs_on_ = true;
    xcb_flush(xcb);
}

void UpQuickSurface::release_grabs()
{
    if (!grabs_on_)
        return;
    xcb_connection_t *xcb = connection();
    if (xcb != nullptr) {
        if (pointer_armed_)
            xcb_ungrab_pointer(xcb, XCB_CURRENT_TIME);
        if (escape_armed_ && escape_code_ != 0 && root_ != XCB_NONE)
            xcb_ungrab_key(xcb, escape_code_, root_, XCB_MOD_MASK_ANY);
        xcb_flush(xcb);
    }
    pointer_armed_ = false;
    escape_armed_ = false;
    grabs_on_ = false;
}

void UpQuickSurface::refresh_escape()
{
    const xcb_keycode_t next = lookup_escape();
    if (!grabs_on_ || !widget_mapped_) {
        escape_code_ = next;
        return;
    }
    xcb_connection_t *xcb = connection();
    if (xcb == nullptr || root_ == XCB_NONE) {
        escape_armed_ = false;
        escape_code_ = next;
        return;
    }
    if (escape_armed_ && escape_code_ != 0)
        xcb_ungrab_key(xcb, escape_code_, root_, XCB_MOD_MASK_ANY);
    escape_code_ = next;
    escape_armed_ = false;
    if (escape_code_ == 0) {
        xcb_flush(xcb);
        return;
    }
    xcb_generic_error_t *error = xcb_request_check(
        xcb, xcb_grab_key_checked(xcb, 0, root_, XCB_MOD_MASK_ANY, escape_code_, XCB_GRAB_MODE_ASYNC,
                                  XCB_GRAB_MODE_ASYNC));
    if (error == nullptr)
        escape_armed_ = true;
    else
        std::free(error);
    xcb_flush(xcb);
}

bool UpQuickSurface::nativeEventFilter(const QByteArray &eventType, void *message, qintptr *)
{
    if (eventType != "xcb_generic_event_t" || message == nullptr)
        return false;
    auto *event = static_cast<xcb_generic_event_t *>(message);
    const uint8_t code = event->response_type & 0x7f;
    if (code == XCB_MAPPING_NOTIFY) {
        auto *mapping = reinterpret_cast<xcb_mapping_notify_event_t *>(event);
        if (mapping->request == XCB_MAPPING_KEYBOARD)
            refresh_escape();
        return false;
    }
    if (!widget_mapped_)
        return false;
    if (code == XCB_KEY_PRESS || code == XCB_KEY_RELEASE) {
        // A failed xcb_grab_key does not claim Escape. Pointer close still runs.
        if (!escape_armed_ || escape_code_ == 0)
            return false;
        auto *key = reinterpret_cast<xcb_key_press_event_t *>(event);
        if (key->event != root_ || key->detail != escape_code_)
            return false;
        if (code == XCB_KEY_PRESS)
            close_popup();
        return true;
    }
    if (code != XCB_BUTTON_PRESS)
        return false;
    auto *button = reinterpret_cast<xcb_button_press_event_t *>(event);
    // Wheel on the bar, and wheel inside the card, do not dismiss.
    if (button->detail >= 4 && button->detail <= 7)
        return false;
    if (button->event == bar_window_)
        return false;
    const xcb_window_t popup = static_cast<xcb_window_t>(winId());
    if (button->event == popup) {
        const bool inside = button->event_x >= 0 && button->event_y >= 0 && button->event_x < width()
            && button->event_y < height();
        if (inside)
            return false;
    }
    close_popup();
    return true;
}

void UpQuickSurface::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    apply_x11();
}

void UpQuickSurface::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), background_);
    const QColor shadow(0, 0, 0, 0x40);
    if (width() > 0 && height() > 0) {
        painter.fillRect(QRect(0, 0, std::min(kShadowPx, width()), height()), shadow);
        painter.fillRect(QRect(std::max(0, width() - kShadowPx), 0, std::min(kShadowPx, width()), height()),
                         shadow);
        painter.fillRect(QRect(0, std::max(0, height() - kShadowPx), width(), std::min(kShadowPx, height())),
                         shadow);
    }
    const int content_w = std::max(0, width() - kChromeW);
    const int content_h = std::max(0, height() - kChromeH);
    if (content_w > 0 && height() > kPadPx) {
        painter.fillRect(QRect(kChromeLeft, kPadPx, content_w, kAccentPx), accent_);
    }
    if (content_w > 0 && content_h > 0) {
        const QRect content(kChromeLeft, kChromeTop, content_w, content_h);
        painter.fillRect(content, fill_);
        // Cached frame only. A tick does not enter JavaScript or rebuild the list.
        painter.save();
        painter.setClipRect(content);
        if (!frame_.isNull())
            painter.drawImage(content.topLeft(), frame_);
        if (draw_urgent_) {
            const QColor stripe(0xf3, 0x8b, 0xa8);
            const int stripe_h = std::min(2, content.height());
            painter.fillRect(QRect(content.x(), content.y(), content.width(), stripe_h), stripe);
        }
        painter.restore();
    }
}

void UpQuickSurface::mousePressEvent(QMouseEvent *event)
{
    // Inside the window, including the shadow, does not dismiss. Right and middle neither.
    if (event != nullptr)
        event->accept();
}

void UpQuickSurface::wheelEvent(QWheelEvent *event)
{
    if (event != nullptr)
        event->accept();
}

void UpQuickSurface::keyPressEvent(QKeyEvent *event)
{
    if (event != nullptr && event->key() == Qt::Key_Escape && widget_mapped_) {
        close_popup();
        return;
    }
    QWidget::keyPressEvent(event);
}

bool UpQuickSurface::event(QEvent *event)
{
    const bool handled = QWidget::event(event);
    if (event->type() == QEvent::WinIdChange)
        apply_x11();
    return handled;
}
