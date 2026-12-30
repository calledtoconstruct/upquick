#pragma once

#include "bar/layout.h"
#include "data/actions.h"
#include "lock.h"
#include "menu/arc.h"
#include "data/weather.h"
#include "data/zones.h"
#include "surface/surface.h"

#include <QAbstractNativeEventFilter>
#include <QByteArray>
#include <QImage>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

class QTimer;
class QObject;
class QEvent;
class QProcess;
class UpQuickBar;
class PulseVolume;
class JsRealm;
class CardPointerFilter;
class WeatherClient;
class MenuWindow;

class DockController : public QAbstractNativeEventFilter, public BarActions, public PopupHost {
    friend class CardPointerFilter;

public:
    explicit DockController(UpQuickBar *bar);
    ~DockController() override;

    // Queries RandR and maps when a connected output is selected.
    // The pin query is bounded by 500 ms from process_start.
    // False only when there is no xcb connection. No output keeps running.
    bool start(std::chrono::steady_clock::time_point process_start);

    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;

    void run_command(const std::string &id) override;
    void focus_workspace(const std::string &name, int index) override;
    void scroll_workspace(int direction) override;
    void scroll_volume(int direction) override;
    void close_popup() override;
    void modules_painted(const std::vector<ModuleSpan> &modules) override;
    void popup_changed(const std::string &module_id, bool mapped) override;
    void popup_settled(int content_width, int content_height) override;
    bool slot_loaded(const std::string &id) override;
    void activate_slot(const std::string &slot) override;
    void begin_desk_edit() override;
    void claim_desk_keyboard() override;
    void end_desk_edit() override;
    void rename_desk(int station, const std::string &text) override;
    void preview_divider(int index, int left, bool commit) override;
    void open_page(const std::string &page);

private:
    void apply();
    void apply_pass();
    void reap_pin_child();
    void load_samples();
    void load_realms();
    void publish();
    void deliver_mapped();
    void remember_seqs();
    void post(std::function<void()> fn);
    void run_internal(const std::string &id);
    std::string snapshot_json(const std::string &name) const;
    JsRealm *realm_for_slot(const std::string &slot) const;
    void take_pointer(QObject *watched, QEvent *event);
    void sample_time();
    void sample_zones();
    void arm_weather();
    void kick_weather();
    void weather_done(WeatherSnapshot snapshot);
    void sample_cpu_memory();
    void sample_network();
    void sample_battery();
    void sample_bluetooth();
    void sample_disk();
    void poll_inputs();
    void sync_name_card();
    void claim_displays_sheet();
    void release_displays_sheet();
    void sync_desk_keyboard();
    void try_i3();
    void note_i3();
    void start_timers();
    void stop_timers();
    void sync_place();
    void refresh_menu_cache();
    void refresh_screens();
    void refresh_bluetooth();
    void poll_signals();
    // The unsuffixed lock. Later polls try again after the holder exits.
    void hold_primary_lock();
    void show_menu_realm(const std::string &slot);
    void close_menu();
    void on_menu_key(const std::string &key);
    void on_menu_pointer(const char *type, double x, double y, int delta);
    void on_shell_request(const std::string &action, const std::string &detail);
    void open_background_chooser();
    void render_backgrounds(int width, int height);
    void nudge_background(int direction);
    void apply_background();
    int current_background_index() const;
    void finish_shell_request(const std::string &action, const std::string &detail);
    void await_command_refresh(const std::string &action, int budget_ms);
    void poll_command_refresh();
    void finish_command_refresh();
    void ensure_notify();
    void read_notify();

    UpQuickBar *bar_ = nullptr;
    UpQuickSurface *surface_ = nullptr;
    std::string pin_;
    bool desk_mode_loaded_ = false;
    std::string desk_mode_text_;
    int desk_base_ = 0;
    int desk_count_ = 10;
    bool split_dragging_ = false;
    bool have_split_preview_ = false;
    std::vector<int> split_base_;
    std::vector<int> split_preview_;
    int pin_child_ = -1;
    ProcessLock primary_lock_;
    bool primary_held_ = false;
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
    ShellConfig config_;
    WeatherSnapshot weather_;
    ZonesSnapshot zones_;
    WeatherClient *weather_client_ = nullptr;
    QTimer *weather_timer_ = nullptr;
    bool weather_busy_ = false;
    bool weather_fetch_ = false;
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
    std::uint64_t seen_time_ = 0;
    std::uint64_t seen_battery_ = 0;
    std::uint64_t seen_cpu_ = 0;
    std::uint64_t seen_memory_ = 0;
    std::uint64_t seen_disk_ = 0;
    std::uint64_t seen_network_ = 0;
    std::uint64_t seen_volume_ = 0;
    std::uint64_t seen_i3_ = 0;
    std::uint64_t seen_theme_ = 0;
    std::uint64_t weather_seq_ = 0;
    std::uint64_t zones_seq_ = 0;
    std::uint64_t seen_weather_ = 0;
    std::uint64_t seen_zones_ = 0;
    std::uint64_t epoch_ = 1;
    bool deliver_queued_ = false;
    std::string open_slot_;
    bool displays_sheet_owned_ = false;
    std::vector<std::unique_ptr<JsRealm>> realms_;
    QObject *posts_ = nullptr;
    CardPointerFilter *pointer_ = nullptr;
    struct BackgroundShot {
        std::string path;
        std::string name;
        QImage image;
    };

    std::unique_ptr<MenuWindow> menu_;
    std::string menu_slot_;
    bool background_open_ = false;
    int background_index_ = 0;
    std::vector<BackgroundShot> backgrounds_;
    std::vector<ArcCard> background_cards_;
    QImage background_frame_;
    std::string menu_page_ = "main";
    std::string apps_cache_ = "{\"apps\":[]}";
    std::string themes_cache_ = "{\"themes\":[]}";
    std::string keys_cache_ = "{\"keys\":[]}";
    bool screens_sampled_ = false;
    std::string screens_cache_ = "{\"outputs\":[]}";
    std::string bluetooth_cache_ = "{\"available\":false,\"powered\":false,\"devices\":[]}";
    FileTextCache bluetooth_file_;
    std::string pick_title_;
    std::vector<std::string> pick_rows_;
    bool pick_waiting_ = false;
    QProcess *notify_ = nullptr;
    std::string notify_buf_;
    std::string pending_refresh_;
    int pending_refresh_ms_ = 0;
};
