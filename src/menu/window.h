#pragma once

#include <QImage>
#include <QWidget>

#include <functional>
#include <string>

class QHideEvent;
class QKeyEvent;
class QMouseEvent;
class QPaintEvent;
class QShowEvent;

// One override-redirect menu. The shell grabs the keyboard. Plugins paint the frame.
class MenuWindow : public QWidget {
public:
    explicit MenuWindow(QWidget *parent = nullptr);

    void open_at(int origin_x, int origin_y, int area_w, int area_h, int width, int height);
    void close_menu();
    bool mapped() const;
    void set_frame(QImage image, bool replace, bool urgent);
    void set_key_handler(std::function<void(const std::string &key)> fn);
    void set_pointer_handler(std::function<void(const char *type, double x, double y)> fn);

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;

private:
    void apply_x11();
    void grab_keyboard();
    void ungrab_keyboard();

    QImage frame_;
    bool grabbed_ = false;
    std::function<void(const std::string &key)> key_fn_;
    std::function<void(const char *type, double x, double y)> pointer_fn_;
};
