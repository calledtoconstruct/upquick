#pragma once

#include "bar/strut.h"
#include "x11/atoms.h"

#include <QWidget>

#include <string>

// The managed top dock. Not override-redirect. No popup.
class UpQuickBar : public QWidget {
public:
    explicit UpQuickBar();

    bool place_on(int output_x, int output_y, int output_width);
    void unmap_dock();
    bool is_mapped() const;

protected:
    void showEvent(QShowEvent *event) override;
    bool event(QEvent *event) override;

private:
    xcb_connection_t *connection() const;
    void ensure_atoms();
    void write_x11();

    DockAtoms atoms_{};
    bool atoms_ready_ = false;
    bool mapped_ = false;
    bool have_rect_ = false;
    DockGeometry geometry_{};
    StrutPartial strut_{};
};
