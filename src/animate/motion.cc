#include "animate/motion.h"

#include "animate/ease.h"

#include <algorithm>
#include <cmath>

MotionPhase PopupMotion::phase() const
{
    return phase_;
}

bool PopupMotion::mapped() const
{
    return mapped_;
}

bool PopupMotion::running() const
{
    return phase_ == MotionPhase::Revealing || phase_ == MotionPhase::Resizing
        || phase_ == MotionPhase::Closing;
}

bool PopupMotion::has_pending() const
{
    return pending_ != MotionIntent::None;
}

MotionIntent PopupMotion::pending_intent() const
{
    return pending_;
}

const MotionBox &PopupMotion::box() const
{
    return box_;
}

int PopupMotion::height_duration_ms() const
{
    return height_.active ? height_.duration_ms : 0;
}

int PopupMotion::width_duration_ms() const
{
    return width_.active ? width_.duration_ms : 0;
}

int PopupMotion::x_duration_ms() const
{
    return x_axis_.active ? x_axis_.duration_ms : 0;
}

int PopupMotion::deadline_ms() const
{
    int deadline = 0;
    if (height_.active)
        deadline = std::max(deadline, height_.duration_ms);
    if (width_.active)
        deadline = std::max(deadline, width_.duration_ms);
    if (x_axis_.active)
        deadline = std::max(deadline, x_axis_.duration_ms);
    return deadline;
}

void PopupMotion::queue_open(const MotionBox &target)
{
    pending_ = MotionIntent::Open;
    pending_box_ = target;
}

bool PopupMotion::queue_size(const MotionBox &target)
{
    if (pending_ == MotionIntent::Close)
        return false;
    if (pending_ == MotionIntent::None && (phase_ == MotionPhase::Closed || phase_ == MotionPhase::Closing))
        return false;
    if (pending_ == MotionIntent::Open) {
        pending_box_ = target;
        return true;
    }
    if (pending_ == MotionIntent::Handoff) {
        pending_box_.x = target.x;
        pending_box_.y = target.y;
        pending_box_.width = target.width;
        pending_box_.height = target.height;
        return true;
    }
    // Same granted size does not restart height. A new anchor still jumps x.
    if (have_grant_ && target.width == grant_.width && target.height == grant_.height
        && target.x == grant_.x) {
        if (pending_ == MotionIntent::Size)
            pending_ = MotionIntent::None;
        return true;
    }
    pending_ = MotionIntent::Size;
    pending_box_ = target;
    return true;
}

void PopupMotion::queue_handoff(const MotionBox &target)
{
    if (phase_ == MotionPhase::Closed && pending_ != MotionIntent::Open)
        return;
    if (phase_ == MotionPhase::Closed && pending_ == MotionIntent::Open) {
        pending_ = MotionIntent::Open;
        pending_box_ = target;
        return;
    }
    pending_ = MotionIntent::Handoff;
    pending_box_ = target;
}

void PopupMotion::note_elapsed(int elapsed_ms)
{
    last_elapsed_ = elapsed_ms < 0 ? 0 : elapsed_ms;
}

void PopupMotion::queue_close()
{
    if (pending_ == MotionIntent::Close)
        return;
    if (pending_ == MotionIntent::None && (phase_ == MotionPhase::Closed || phase_ == MotionPhase::Closing))
        return;
    // Close before the first frame drops the open. The window stays unmapped.
    if (pending_ == MotionIntent::Open && phase_ == MotionPhase::Closed) {
        pending_ = MotionIntent::None;
        return;
    }
    pending_ = MotionIntent::Close;
}

bool PopupMotion::commit()
{
    if (pending_ == MotionIntent::None)
        return false;
    const MotionIntent kind = pending_;
    const MotionBox target = pending_box_;
    const int elapsed = last_elapsed_;
    pending_ = MotionIntent::None;
    if (kind == MotionIntent::Open)
        start_open(target);
    else if (kind == MotionIntent::Close)
        start_close();
    else if (kind == MotionIntent::Size)
        start_size(target, elapsed);
    else if (kind == MotionIntent::Handoff)
        start_handoff(target, elapsed);
    return true;
}

void PopupMotion::force_unmap()
{
    pending_ = MotionIntent::None;
    height_.active = false;
    width_.active = false;
    x_axis_.active = false;
    box_.height = kHiddenPx;
    mapped_ = false;
    phase_ = MotionPhase::Closed;
}

int PopupMotion::sample_axis(const Axis &axis, int elapsed) const
{
    if (!axis.active || axis.duration_ms <= 0 || elapsed >= axis.duration_ms)
        return axis.to;
    const double t = static_cast<double>(elapsed) / static_cast<double>(axis.duration_ms);
    const double eased = axis.ease_in ? ease_in_cubic(t) : ease_out_cubic(t);
    const int value =
        axis.from + static_cast<int>(std::lround(static_cast<double>(axis.to - axis.from) * eased));
    if (std::abs(axis.to - value) <= kSnapPx)
        return axis.to;
    return value;
}

void PopupMotion::sample_into_box(int elapsed)
{
    if (height_.active)
        box_.height = std::max(1, sample_axis(height_, elapsed));
    if (width_.active)
        box_.width = std::max(1, sample_axis(width_, elapsed));
    if (x_axis_.active)
        box_.x = sample_axis(x_axis_, elapsed);
}

void PopupMotion::begin_height(int to, int duration_ms, bool ease_in)
{
    to = std::max(1, to);
    if (duration_ms <= 0 || std::abs(to - box_.height) <= kSnapPx) {
        box_.height = to;
        height_.active = false;
        height_.from = to;
        height_.to = to;
        height_.duration_ms = 0;
        height_.ease_in = ease_in;
        return;
    }
    height_.active = true;
    height_.from = box_.height;
    height_.to = to;
    height_.duration_ms = duration_ms;
    height_.ease_in = ease_in;
}

void PopupMotion::begin_width(int to, int duration_ms)
{
    to = std::max(1, to);
    if (duration_ms <= 0 || std::abs(to - box_.width) <= kSnapPx) {
        box_.width = to;
        width_.active = false;
        width_.from = to;
        width_.to = to;
        width_.duration_ms = 0;
        return;
    }
    width_.active = true;
    width_.from = box_.width;
    width_.to = to;
    width_.duration_ms = duration_ms;
    width_.ease_in = false;
}

void PopupMotion::begin_x(int to, int duration_ms)
{
    if (duration_ms <= 0 || std::abs(to - box_.x) <= kSnapPx) {
        box_.x = to;
        x_axis_.active = false;
        x_axis_.from = to;
        x_axis_.to = to;
        x_axis_.duration_ms = 0;
        return;
    }
    x_axis_.active = true;
    x_axis_.from = box_.x;
    x_axis_.to = to;
    x_axis_.duration_ms = duration_ms;
    x_axis_.ease_in = false;
}

void PopupMotion::start_open(const MotionBox &target)
{
    const bool resume = mapped_ && phase_ != MotionPhase::Closed;
    if (resume)
        sample_into_box(last_elapsed_);
    box_.x = target.x;
    box_.y = target.y;
    box_.width = std::max(1, target.width);
    box_.height = std::max(1, resume ? box_.height : kHiddenPx);
    width_.active = false;
    x_axis_.active = false;
    grant_ = target;
    grant_.width = box_.width;
    grant_.height = std::max(1, target.height);
    grant_.x = box_.x;
    grant_.y = box_.y;
    have_grant_ = true;
    begin_height(grant_.height, kOpenMs, false);
    mapped_ = true;
    phase_ = height_.active ? MotionPhase::Revealing : MotionPhase::Open;
}

void PopupMotion::start_close()
{
    sample_into_box(last_elapsed_);
    width_.active = false;
    x_axis_.active = false;
    begin_height(kHiddenPx, kCloseMs, true);
    mapped_ = true;
    phase_ = MotionPhase::Closing;
}

void PopupMotion::start_size(const MotionBox &target, int elapsed)
{
    const bool same_w = have_grant_ && target.width == grant_.width;
    const bool same_h = have_grant_ && target.height == grant_.height;
    const int h_left = height_.active ? std::max(0, height_.duration_ms - elapsed) : 0;
    const int w_left = width_.active ? std::max(0, width_.duration_ms - elapsed) : 0;
    const bool h_was = height_.active;
    const bool w_was = width_.active;
    const int h_to = height_.to;
    const int w_to = width_.to;
    const bool h_ease_in = height_.ease_in;
    sample_into_box(elapsed);

    // requestSize does not animate x. y stays.
    box_.x = target.x;
    x_axis_.active = false;

    if (!same_w) {
        const int dur = w_was ? std::min(w_left, kResizeMs) : kResizeMs;
        begin_width(target.width, dur);
    } else if (w_was && w_left > 0 && std::abs(w_to - box_.width) > kSnapPx) {
        width_.from = box_.width;
        width_.to = w_to;
        width_.duration_ms = w_left;
        width_.ease_in = false;
        width_.active = true;
    } else {
        if (w_was)
            box_.width = std::max(1, w_to);
        width_.active = false;
    }

    if (!same_h) {
        const int dur = h_was ? std::min(h_left, kResizeMs) : kResizeMs;
        begin_height(target.height, dur, false);
    } else if (h_was && h_left > 0 && std::abs(h_to - box_.height) > kSnapPx) {
        height_.from = box_.height;
        height_.to = h_to;
        height_.duration_ms = h_left;
        height_.ease_in = h_ease_in;
        height_.active = true;
    } else {
        if (h_was)
            box_.height = std::max(1, h_to);
        height_.active = false;
    }

    grant_.x = box_.x;
    grant_.y = box_.y;
    grant_.width = target.width;
    grant_.height = target.height;
    have_grant_ = true;
    mapped_ = true;
    phase_ = (height_.active || width_.active) ? MotionPhase::Resizing : MotionPhase::Open;
}

void PopupMotion::start_handoff(const MotionBox &target, int elapsed)
{
    const bool was_revealing = phase_ == MotionPhase::Revealing;
    const int h_left = height_.active ? std::max(0, height_.duration_ms - elapsed) : 0;
    const int w_left = width_.active ? std::max(0, width_.duration_ms - elapsed) : 0;
    const bool h_was = height_.active;
    const bool w_was = width_.active;
    const bool same_w = have_grant_ && target.width == grant_.width;
    const bool same_h = have_grant_ && target.height == grant_.height;
    sample_into_box(elapsed);
    // The old curve stops here, including a close. The new one does not start at 1 px.
    height_.active = false;
    width_.active = false;
    x_axis_.active = false;

    box_.y = target.y;
    begin_x(target.x, kHandoffMs);

    // A reveal keeps moving for min(time left, 120), even when the size is unchanged.
    // Any other unchanged height freezes, so a handoff cancels a close without going to 1 px.
    if (was_revealing) {
        begin_height(target.height, std::min(h_left, kResizeMs), false);
    } else if (!same_h) {
        if (std::abs(box_.height - std::max(1, target.height)) <= kSnapPx)
            box_.height = std::max(1, target.height);
        else {
            const int dur = h_was ? std::min(h_left, kResizeMs) : kResizeMs;
            begin_height(target.height, dur, false);
        }
    }

    if (!same_w) {
        const int dur = w_was ? std::min(w_left, kResizeMs) : kResizeMs;
        begin_width(target.width, dur);
    }

    grant_ = target;
    grant_.y = box_.y;
    grant_.width = std::max(1, target.width);
    grant_.height = std::max(1, target.height);
    have_grant_ = true;
    mapped_ = true;
    if (height_.active || width_.active || x_axis_.active)
        phase_ = MotionPhase::Resizing;
    else
        phase_ = MotionPhase::Open;
}

MotionFrame PopupMotion::finish_frame()
{
    if (phase_ == MotionPhase::Closing) {
        box_.height = kHiddenPx;
        height_.active = false;
        width_.active = false;
        x_axis_.active = false;
        mapped_ = false;
        phase_ = MotionPhase::Closed;
        return snapshot();
    }
    if (height_.active)
        box_.height = std::max(1, height_.to);
    if (width_.active)
        box_.width = std::max(1, width_.to);
    if (x_axis_.active)
        box_.x = x_axis_.to;
    height_.active = false;
    width_.active = false;
    x_axis_.active = false;
    mapped_ = true;
    phase_ = MotionPhase::Open;
    return snapshot();
}

MotionFrame PopupMotion::snapshot() const
{
    MotionFrame frame;
    frame.phase = phase_;
    frame.box = box_;
    frame.mapped = mapped_;
    return frame;
}

MotionFrame PopupMotion::frame(int elapsed_ms)
{
    if (elapsed_ms < 0)
        elapsed_ms = 0;
    last_elapsed_ = elapsed_ms;
    if (phase_ == MotionPhase::Closed || phase_ == MotionPhase::Open)
        return snapshot();
    if (elapsed_ms > kWallMs)
        return finish_frame();

    if (height_.active)
        box_.height = std::max(1, sample_axis(height_, elapsed_ms));
    if (width_.active)
        box_.width = std::max(1, sample_axis(width_, elapsed_ms));
    if (x_axis_.active)
        box_.x = sample_axis(x_axis_, elapsed_ms);

    if (phase_ == MotionPhase::Closing) {
        const bool at_end = !height_.active || elapsed_ms >= height_.duration_ms || box_.height <= kHiddenPx;
        if (at_end)
            return finish_frame();
        return snapshot();
    }
    if (phase_ == MotionPhase::Revealing) {
        const bool at_end = !height_.active || elapsed_ms >= height_.duration_ms || box_.height == height_.to;
        if (at_end)
            return finish_frame();
        return snapshot();
    }
    if (phase_ == MotionPhase::Resizing && elapsed_ms >= deadline_ms())
        return finish_frame();
    return snapshot();
}
