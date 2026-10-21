#pragma once

#include "animate/geom.h"
#include "animate/motion.h"
#include "x11/atoms.h"

#include <QAbstractNativeEventFilter>
#include <QByteArray>
#include <QColor>
#include <QElapsedTimer>
#include <QImage>
#include <QWidget>

#include <string>

#include <xcb/xcb.h>

class QTimer;

class PopupHost {
public:
    virtual ~PopupHost() = default;
    // module_id is empty once the popup is unmapped. Handoff changes it without an unmap.
    virtual void popup_changed(const std::string &module_id, bool mapped) = 0;
    // Content size, after chrome. Fires once when a motion settles while mapped.
    virtual void popup_settled(int content_width, int content_height) { (void)content_width; (void)content_height; }
};

enum class SurfaceResult { Ok, Range, Closed, NoAnchor };

struct SurfaceGrant {
    SurfaceResult result = SurfaceResult::Closed;
    int width = 0;
    int height = 0;
    bool clamped = false;
    int scale = 1;
};

// One popup. Qt::Popup, ToolTip, and BypassWindowManagerHint stay off.
// Override-redirect and POPUP_MENU are written with xcb. There is no strut.
class UpQuickSurface : public QWidget, public QAbstractNativeEventFilter {
public:
    explicit UpQuickSurface(QWidget *parent = nullptr);
    ~UpQuickSurface() override;

    void set_host(PopupHost *host);
    void set_place(const PopupPlace &place);
    void set_bar_window(xcb_window_t window);
    void set_theme(const std::string &background, const std::string &accent);
    void set_content_fill(const std::string &hex);
    // replace is false when onDraw throws: the last frame stays, and the stripe is shown.
    void set_cached_frame(QImage image, bool replace, bool urgent);

    // C++ stand-in for the plugin. No JavaScript. Does not run from a bar click.
    SurfaceGrant open_module(const std::string &module_id, double width, double height);
    SurfaceGrant request_size(double width, double height);
    SurfaceGrant handoff_module(const std::string &module_id, double width, double height);
    void close_popup();
    // Fullscreen and a moved output. Not the close curve.
    void unmap_popup();

    bool popup_mapped() const;
    const std::string &owner_module() const;

    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;

protected:
    void showEvent(QShowEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    bool event(QEvent *event) override;

private:
    xcb_connection_t *connection() const;
    void ensure_x11();
    void apply_x11();
    void catch_up();
    void schedule();
    void present();
    void on_tick();
    void follow(const MotionFrame &frame, bool new_motion);
    int elapsed_now() const;
    const ModuleSpan *find_module(const std::string &id) const;
    SurfaceGrant make_box(const ModuleSpan &module, double width, double height, MotionBox *box) const;
    void install_grabs();
    void release_grabs();
    void refresh_escape();
    xcb_keycode_t lookup_escape() const;
    void notify();

    PopupHost *host_ = nullptr;
    PopupPlace place_{};
    PopupMotion motion_;
    QTimer *timer_ = nullptr;
    QElapsedTimer clock_;
    PopupAtoms atoms_{};
    bool atoms_ready_ = false;
    bool filter_on_ = false;
    bool present_queued_ = false;
    bool widget_mapped_ = false;
    bool grabs_on_ = false;
    bool pointer_armed_ = false;
    bool escape_armed_ = false;
    xcb_window_t root_ = XCB_NONE;
    xcb_window_t bar_window_ = XCB_NONE;
    xcb_keycode_t escape_code_ = 0;
    std::string owner_;
    std::string queued_owner_;
    std::string anchor_id_;
    std::string notified_owner_;
    bool notified_mapped_ = false;
    bool settled_sent_ = false;
    int epoch_ = 0;
    QColor background_{0x1e, 0x1e, 0x2e};
    QColor accent_{0x89, 0xb4, 0xfa};
    QColor fill_{0x31, 0x32, 0x44};
    QImage frame_;
    bool draw_urgent_ = false;
};
