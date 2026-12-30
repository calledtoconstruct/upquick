#pragma once

#include <QAbstractNativeEventFilter>
#include <QByteArray>
#include <QImage>
#include <QWidget>

#include <functional>
#include <string>

class QHideEvent;
class QKeyEvent;
class QMouseEvent;
class QPaintEvent;
class QShowEvent;
class QWheelEvent;

// One override-redirect menu. The shell grabs the keyboard and reads key events
// itself. Qt delivers a grab to the focused window, which is not this menu.
class MenuWindow : public QWidget, public QAbstractNativeEventFilter {
public:
    explicit MenuWindow(QWidget *parent = nullptr);
    ~MenuWindow() override;

    void open_at(int origin_x, int origin_y, int area_w, int area_h, int width, int height);
    void close_menu();
    bool mapped() const;
    void set_frame(QImage image, bool replace, bool urgent);
    void set_clear(bool clear);
    void set_key_handler(std::function<void(const std::string &key)> fn);
    void set_pointer_handler(std::function<void(const char *type, double x, double y, int delta)> fn);
    void set_close_handler(std::function<void()> fn);

    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    void apply_x11();
    void install_filter();
    void remove_filter();
    void grab_keyboard();
    void ungrab_keyboard();
    void grab_pointer();
    void ungrab_pointer();
    void take_key(const std::string &key);

    void sync_kind();

    QImage frame_;
    bool grabbed_ = false;
    bool pointer_grabbed_ = false;
    bool x11_ready_ = false;
    bool filter_on_ = false;
    bool clear_ = false;
    std::function<void(const std::string &key)> key_fn_;
    std::function<void(const char *type, double x, double y, int delta)> pointer_fn_;
    std::function<void()> close_fn_;
};
