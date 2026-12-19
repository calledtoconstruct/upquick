#pragma once

#include "bar/layout.h"
#include "bar/strut.h"
#include "x11/atoms.h"

#include <QColor>
#include <QPoint>
#include <QRect>
#include <QWidget>

#include <chrono>
#include <string>
#include <vector>

class QTimer;

// The managed top dock. Not override-redirect. No popup.
class UpQuickBar : public QWidget {
public:
    explicit UpQuickBar();
    ~UpQuickBar() override;

    bool place_on(int output_x, int output_y, int output_width);
    void unmap_dock();
    bool is_mapped() const;
    void set_actions(BarActions *actions);
    void set_row(const BarRow &row);
    // 160×36 card centered on this output, with the pin name in the center.
    void set_name_card(bool show, const std::string &name, int output_x, int output_y, int output_width,
                       int output_height);
    // True only when this process holds the X keyboard grab.
    bool grab_desk_keyboard();
    void release_desk_keyboard();
    void drop_desk_keyboard();
    void retry_desk_keyboard();
    // Super+E. Enter edit on this bar, or leave if edit mode is already on.
    void toggle_desk_edit(int index);
    void set_popup_module(const std::string &id);
    std::vector<ModuleSpan> module_rects() const;

protected:
    void showEvent(QShowEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    bool event(QEvent *event) override;

private:
    xcb_connection_t *connection() const;
    void ensure_atoms();
    void write_x11();
    QColor color_from(const std::string &hex, const QColor &fallback) const;
    void handle_workspace_press(const ModuleView &module, const QRect &rect);
    void begin_chip_press(const ModuleView &module, const QRect &rect);
    void open_desk_edit();
    void leave_desk_edit();
    void select_desk_station(int index);
    void select_desk_divider(int index);
    void nudge_desk_divider(int direction);
    void apply_draft_label();
    void arm_gesture_timer(int ms, bool hold);
    void on_gesture_timer();
    void focus_saved_workspace();
    void clear_chip_gesture();
    void grab_bar_mouse();
    void release_bar_mouse();
    int gesture_elapsed_ms() const;
    void begin_divider_drag(int index);
    void update_divider_drag(const QPoint &point, bool commit);
    int divider_left_at(const QPoint &point) const;
    void apply_desk_pointer(const QPoint &point);
    void sync_caret();
    int caret_elapsed_ms() const;

    DockAtoms atoms_{};
    bool atoms_ready_ = false;
    bool mapped_ = false;
    bool have_rect_ = false;
    DockGeometry geometry_{};
    StrutPartial strut_{};
    BarRow row_{};
    BarActions *actions_ = nullptr;
    std::string popup_module_;

    struct Hit {
        QRect rect;
        ModuleView module;
    };
    std::vector<Hit> hits_;

    QTimer *gesture_timer_ = nullptr;
    QTimer *caret_timer_ = nullptr;
    bool caret_timing_ = false;
    int caret_period_ms_ = 1000;
    std::chrono::steady_clock::time_point caret_started_{};
    bool timer_holds_ = false;
    bool mouse_held_ = false;
    struct ChipGesture {
        bool active = false;
        bool pressed = false;
        bool moved = false;
        bool show_pending = false;
        bool suppress_show = false;
        int presses = 0;
        int index = 0;
        std::string name;
        QRect rect;
        std::chrono::steady_clock::time_point started{};
    };
    ChipGesture chip_;
    // This bar took the keyboard. Other bars paint edit mode and do not grab.
    bool keyboard_edit_ = false;
    bool desk_grabbed_ = false;
    bool grab_failed_logged_ = false;
    int selected_station_ = 0;
    int selected_index_ = 0;
    int selected_divider_ = -1;
    std::string draft_;
    bool divider_armed_ = false;
    int divider_press_x_ = 0;
    bool divider_drag_ = false;
    int divider_index_ = 0;
    int divider_left_ = 0;
    std::vector<QRect> divider_chips_;
    QWidget *name_card_ = nullptr;
    std::string name_card_text_;
    int name_card_x_ = 0;
    int name_card_y_ = 0;
    int name_card_w_ = 0;
    int name_card_h_ = 0;
};
