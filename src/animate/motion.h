#pragma once

// One popup motion. No timer and no X. The shell samples it.
inline constexpr int kOpenMs = 180;
inline constexpr int kCloseMs = 140;
inline constexpr int kResizeMs = 120;
inline constexpr int kHandoffMs = 80;
inline constexpr int kWallMs = 250;
inline constexpr int kSnapPx = 2;
inline constexpr int kHiddenPx = 1;
inline constexpr int kTickMs = 16;

enum class MotionPhase { Closed, Revealing, Open, Resizing, Closing };

enum class MotionIntent { None, Open, Size, Handoff, Close };

struct MotionBox {
    int x = 0;
    int y = 0;
    int width = 1;
    int height = kHiddenPx;
};

struct MotionFrame {
    MotionPhase phase = MotionPhase::Closed;
    MotionBox box;
    bool mapped = false;
};

// Height and x can finish on different deadlines. The phase waits for the longer one.
// A handoff's 80 ms x move does not stretch a shorter height deadline out to 120 ms.
class PopupMotion {
public:
    MotionPhase phase() const;
    bool mapped() const;
    bool running() const;
    bool has_pending() const;
    MotionIntent pending_intent() const;
    const MotionBox &box() const;
    int height_duration_ms() const;
    int width_duration_ms() const;
    int x_duration_ms() const;
    int deadline_ms() const;

    void queue_open(const MotionBox &target);
    // False after close has started, or when the window is closed. Close wins over a queued size.
    bool queue_size(const MotionBox &target);
    void queue_handoff(const MotionBox &target);
    void queue_close();
    // Records the clock for the next commit without sampling. Ticks still call frame().
    void note_elapsed(int elapsed_ms);
    // Applies one queued intent. False when nothing was queued. A second close is not queued.
    bool commit();
    void force_unmap();

    // Elapsed is milliseconds since the current motion started. Past 250 ms jumps to the end.
    MotionFrame frame(int elapsed_ms);

private:
    struct Axis {
        bool active = false;
        int from = 0;
        int to = 0;
        int duration_ms = 0;
        bool ease_in = false;
    };

    void sample_into_box(int elapsed);
    void begin_height(int to, int duration_ms, bool ease_in);
    void begin_width(int to, int duration_ms);
    void begin_x(int to, int duration_ms);
    int sample_axis(const Axis &axis, int elapsed) const;
    void start_open(const MotionBox &target);
    void start_close();
    void start_size(const MotionBox &target, int elapsed);
    void start_handoff(const MotionBox &target, int elapsed);
    MotionFrame finish_frame();
    MotionFrame snapshot() const;

    MotionPhase phase_ = MotionPhase::Closed;
    bool mapped_ = false;
    bool have_grant_ = false;
    MotionBox box_{};
    MotionBox grant_{};
    Axis height_{};
    Axis width_{};
    Axis x_axis_{};
    MotionIntent pending_ = MotionIntent::None;
    MotionBox pending_box_{};
    int last_elapsed_ = 0;
};
