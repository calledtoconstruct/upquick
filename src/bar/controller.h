#pragma once

#include "bar/layout.h"
#include "data/actions.h"
#include "surface/surface.h"

#include <QAbstractNativeEventFilter>
#include <QByteArray>

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

class QTimer;
class UpQuickBar;
class PulseVolume;

class DockController : public QAbstractNativeEventFilter, public BarActions, public PopupHost {
public:
    explicit DockController(UpQuickBar *bar);
    ~DockController() override;

    // Queries RandR and maps when a connected output is selected.
    // The pin query is bounded by 500 ms from process_start.
    // False only when there is no xcb connection. No output keeps running.
    bool start(std::chrono::steady_clock::time_point process_start);

    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;

    void run_command(const std::string &id) override;
    void focus_workspace(const std::string &name) override;
    void scroll_workspace(int direction) override;
    void scroll_volume(int direction) override;
    void close_popup() override;
    void modules_painted(const std::vector<ModuleSpan> &modules) override;
    void popup_changed(const std::string &module_id, bool mapped) override;

private:
    void apply();
    void apply_pass();
    void reap_pin_child();
    void load_samples();
    void publish();
    void sample_time();
    void sample_cpu_memory();
    void sample_network();
    void sample_battery();
    void sample_disk();
    void poll_inputs();
    void try_i3();
    void note_i3();
    void start_timers();
    void stop_timers();
    void sync_place();

    UpQuickBar *bar_ = nullptr;
    UpQuickSurface *surface_ = nullptr;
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

    ActionRunner actions_;
    PulseVolume *pulse_ = nullptr;
    I3Client i3_;
    std::vector<QTimer *> timers_;
    bool timers_started_ = false;

    TimeSnapshot time_;
    BatterySnapshot battery_;
    CpuSnapshot cpu_;
    CpuTimes cpu_times_;
    bool have_cpu_times_ = false;
    MemorySnapshot memory_;
    DiskSnapshot disk_;
    NetworkSnapshot network_;
    VolumeSnapshot volume_;
    I3Snapshot i3_snapshot_;
    ThemeSnapshot theme_;
    std::uint64_t time_seq_ = 0;
    std::uint64_t battery_seq_ = 0;
    std::uint64_t cpu_seq_ = 0;
    std::uint64_t memory_seq_ = 0;
    std::uint64_t disk_seq_ = 0;
    std::uint64_t network_seq_ = 0;
    std::uint64_t volume_seq_ = 0;
    std::uint64_t i3_seq_ = 0;
    std::uint64_t pulse_generation_ = 0;
    std::uint64_t i3_generation_ = 0;
};
