#pragma once

#include <QAbstractNativeEventFilter>
#include <QByteArray>

#include <chrono>
#include <string>

class UpQuickBar;

class DockController : public QAbstractNativeEventFilter {
public:
    explicit DockController(UpQuickBar *bar);
    ~DockController() override;

    // Queries RandR and maps when a connected output is selected.
    // The pin query is bounded by 500 ms from process_start.
    // False only when there is no xcb connection. No output keeps running.
    bool start(std::chrono::steady_clock::time_point process_start);

    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;

private:
    void apply();
    void apply_pass();
    void reap_pin_child();

    UpQuickBar *bar_ = nullptr;
    std::string pin_;
    int pin_child_ = -1;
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
