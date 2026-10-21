#pragma once

#include "bar/layout.h"
#include "bar/strut.h"
#include "x11/atoms.h"

#include <QColor>
#include <QRect>
#include <QWidget>

#include <string>
#include <vector>

// The managed top dock. Not override-redirect. No popup.
class UpQuickBar : public QWidget {
public:
    explicit UpQuickBar();

    bool place_on(int output_x, int output_y, int output_width);
    void unmap_dock();
    bool is_mapped() const;
    void set_actions(BarActions *actions);
    void set_row(const BarRow &row);
    void set_popup_module(const std::string &id);
    std::vector<ModuleSpan> module_rects() const;

protected:
    void showEvent(QShowEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    bool event(QEvent *event) override;

private:
    xcb_connection_t *connection() const;
    void ensure_atoms();
    void write_x11();
    QColor color_from(const std::string &hex, const QColor &fallback) const;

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
};
