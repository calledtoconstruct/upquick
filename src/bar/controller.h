#pragma once

#include <QAbstractNativeEventFilter>
#include <QByteArray>

#include <string>

class UpQuickBar;

class DockController : public QAbstractNativeEventFilter {
public:
    explicit DockController(UpQuickBar *bar);
    ~DockController() override;

    // Queries RandR and maps when a connected output is selected.
    // False only when there is no xcb connection. No output keeps running.
    bool start();

    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;

private:
    void apply();
    void apply_pass();

    UpQuickBar *bar_ = nullptr;
    std::string pin_;
    bool have_output_ = false;
    bool saw_no_output_ = false;
    bool applying_ = false;
    bool apply_again_ = false;
    bool filter_installed_ = false;
    bool randr_selected_ = false;
    int randr_base_ = -1;
    std::string output_name_;
    int x_ = 0;
    int y_ = 0;
    int width_ = 0;
    int height_ = 0;
};
