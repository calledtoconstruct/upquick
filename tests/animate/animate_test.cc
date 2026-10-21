#include "animate/ease.h"
#include "animate/geom.h"
#include "animate/motion.h"

#include <cmath>
#include <cstdio>

namespace {

int g_failures = 0;

void fail(int line, const char *text)
{
    std::fprintf(stderr, "fail animate_test.cc:%d: %s\n", line, text);
    ++g_failures;
}

void expect(bool condition, const char *text, int line)
{
    if (!condition)
        fail(line, text);
}

void expect_int(int actual, int wanted, const char *text, int line)
{
    if (actual == wanted)
        return;
    std::fprintf(stderr, "fail animate_test.cc:%d: %s actual=%d wanted=%d\n", line, text, actual,
                 wanted);
    ++g_failures;
}

void expect_real(double actual, double wanted, const char *text, int line)
{
    if (actual == wanted)
        return;
    std::fprintf(stderr, "fail animate_test.cc:%d: %s actual=%g wanted=%g\n", line, text, actual, wanted);
    ++g_failures;
}

MotionBox box_at(int x, int y, int width, int height)
{
    MotionBox box;
    box.x = x;
    box.y = y;
    box.width = width;
    box.height = height;
    return box;
}

void settle_open(PopupMotion *motion, const MotionBox &box)
{
    motion->queue_open(box);
    expect(motion->commit(), "open commits", __LINE__);
    motion->frame(kOpenMs);
}

void check_ease()
{
    expect_real(ease_out_cubic(0.0), 0.0, "ease-out at 0", __LINE__);
    expect_real(ease_out_cubic(0.5), 0.875, "ease-out at 1/2", __LINE__);
    expect_real(ease_out_cubic(1.0), 1.0, "ease-out at 1", __LINE__);
    expect_real(ease_in_cubic(0.0), 0.0, "ease-in at 0", __LINE__);
    expect_real(ease_in_cubic(0.5), 0.125, "ease-in at 1/2", __LINE__);
    expect_real(ease_in_cubic(1.0), 1.0, "ease-in at 1", __LINE__);
}

void check_open_and_cap()
{
    const MotionBox box = box_at(40, -4, 220, 181);
    PopupMotion motion;
    motion.queue_open(box);
    expect(motion.commit(), "open commits", __LINE__);
    const MotionFrame at0 = motion.frame(0);
    expect(at0.phase == MotionPhase::Revealing, "open starts revealing", __LINE__);
    expect(at0.mapped, "open is mapped", __LINE__);
    expect_int(at0.box.height, 1, "open starts at 1 px", __LINE__);
    expect_int(at0.box.x, 40, "x is final on the first frame", __LINE__);
    expect_int(at0.box.y, -4, "y does not move", __LINE__);
    expect_int(at0.box.width, 220, "width is final on the first frame", __LINE__);
    expect_int(motion.height_duration_ms(), 180, "open height is 180 ms", __LINE__);
    expect_int(motion.x_duration_ms(), 0, "open does not move x", __LINE__);

    const MotionFrame at90 = motion.frame(90);
    expect(at90.phase == MotionPhase::Revealing, "90 ms is still revealing", __LINE__);
    expect_int(at90.box.height, 159, "ease-out halfway is 159", __LINE__);
    expect_int(at90.box.y, -4, "y stays", __LINE__);
    expect_int(at90.box.width, 220, "width stays", __LINE__);

    const MotionFrame at100 = motion.frame(100);
    expect(at100.phase == MotionPhase::Revealing, "100 ms is not the end", __LINE__);
    const MotionFrame at180 = motion.frame(180);
    expect(at180.phase == MotionPhase::Open, "180 ms settles", __LINE__);
    expect(at180.mapped, "settled open stays mapped", __LINE__);
    expect_int(at180.box.height, 181, "open ends at the grant", __LINE__);

    PopupMotion past;
    past.queue_open(box);
    past.commit();
    const MotionFrame at200 = past.frame(200);
    expect(at200.phase == MotionPhase::Open, "200 ms is past the open duration", __LINE__);
    expect_int(at200.box.height, 181, "200 ms is the grant", __LINE__);

    PopupMotion stalled;
    stalled.queue_open(box);
    stalled.commit();
    const MotionFrame at251 = stalled.frame(251);
    expect(at251.phase == MotionPhase::Open, "251 ms jumps to the open end", __LINE__);
    expect(at251.mapped, "wall cap keeps an open mapped", __LINE__);
    expect_int(at251.box.height, 181, "wall cap lands on the grant", __LINE__);

    PopupMotion closing;
    settle_open(&closing, box);
    closing.queue_close();
    expect(closing.commit(), "close commits", __LINE__);
    const MotionFrame shut = closing.frame(251);
    expect(shut.phase == MotionPhase::Closed, "251 ms jumps to the close end", __LINE__);
    expect(!shut.mapped, "close wall cap unmaps", __LINE__);
    expect_int(shut.box.height, 1, "close wall cap is 1 px", __LINE__);

    PopupMotion curve;
    settle_open(&curve, box_at(40, -4, 220, 201));
    curve.queue_close();
    curve.commit();
    const MotionFrame mid = curve.frame(70);
    expect(mid.phase == MotionPhase::Closing, "70 ms is still closing", __LINE__);
    expect(mid.mapped, "close stays mapped before 1 px", __LINE__);
    expect_int(mid.box.height, 176, "ease-in halfway is 176", __LINE__);
}

void check_settled_handoff()
{
    const MotionBox box = box_at(40, -4, 220, 181);
    PopupMotion motion;
    settle_open(&motion, box);
    MotionBox next = box;
    next.x = 440;
    motion.queue_handoff(next);
    expect(motion.commit(), "handoff commits", __LINE__);
    expect_int(motion.height_duration_ms(), 0, "unchanged height does not restart", __LINE__);
    expect_int(motion.x_duration_ms(), 80, "handoff x is 80 ms", __LINE__);
    expect_int(motion.deadline_ms(), 80, "settled handoff ends at 80 ms", __LINE__);
    expect(motion.frame(0).phase == MotionPhase::Resizing, "handoff is resizing", __LINE__);
    expect_int(motion.frame(0).box.height, 181, "height stays on the first handoff frame", __LINE__);
    expect(motion.frame(79).phase == MotionPhase::Resizing, "79 ms is not 120", __LINE__);
    const MotionFrame done = motion.frame(80);
    expect(done.phase == MotionPhase::Open, "80 ms settles", __LINE__);
    expect(done.mapped, "handoff stays mapped", __LINE__);
    expect_int(done.box.x, 440, "handoff x arrives", __LINE__);
    expect_int(done.box.height, 181, "height is unchanged at 80 ms", __LINE__);
    expect(!motion.running(), "not still running at 80", __LINE__);
}

void check_reveal_interrupt()
{
    const MotionBox tall = box_at(40, -4, 220, 401);

    PopupMotion long_left;
    long_left.queue_open(tall);
    long_left.commit();
    long_left.frame(30);
    MotionBox hand = tall;
    hand.x = tall.x + 400;
    long_left.queue_handoff(hand);
    expect(long_left.commit(), "interrupt commits", __LINE__);
    expect_int(long_left.height_duration_ms(), 120, "T=150 caps height at 120", __LINE__);
    expect_int(long_left.x_duration_ms(), 80, "x stays 80", __LINE__);
    expect_int(long_left.deadline_ms(), 120, "deadline is the longer height", __LINE__);
    expect(long_left.frame(80).phase == MotionPhase::Resizing, "80 ms waits for height", __LINE__);
    expect(long_left.frame(119).phase == MotionPhase::Resizing, "119 ms is still resizing", __LINE__);
    const MotionFrame at120 = long_left.frame(120);
    expect(at120.phase == MotionPhase::Open, "120 ms settles the interrupt", __LINE__);
    expect_int(at120.box.height, 401, "height reaches the reveal target", __LINE__);
    expect_int(at120.box.x, hand.x, "x arrives with the height", __LINE__);

    PopupMotion short_left;
    short_left.queue_open(tall);
    short_left.commit();
    short_left.frame(130);
    hand.x = tall.x + 400;
    short_left.queue_handoff(hand);
    short_left.commit();
    expect_int(short_left.height_duration_ms(), 50, "T=50 is not raised to 120", __LINE__);
    expect_int(short_left.x_duration_ms(), 80, "x is still 80", __LINE__);
    expect_int(short_left.deadline_ms(), 80, "80 ms x is the longer deadline", __LINE__);
    const MotionFrame height_done = short_left.frame(50);
    expect_int(height_done.box.height, 401, "height finishes at its own deadline", __LINE__);
    expect(height_done.phase == MotionPhase::Resizing, "phase waits for x", __LINE__);
    expect(short_left.frame(79).phase == MotionPhase::Resizing, "79 ms is still resizing", __LINE__);
    const MotionFrame at80 = short_left.frame(80);
    expect(at80.phase == MotionPhase::Open, "ends at 80, not 120", __LINE__);
    expect_int(at80.box.height, 401, "height stayed at the target", __LINE__);
    expect_int(at80.box.x, hand.x, "x arrives at 80", __LINE__);

    PopupMotion mid_left;
    mid_left.queue_open(tall);
    mid_left.commit();
    mid_left.frame(80);
    hand.x = tall.x + 400;
    mid_left.queue_handoff(hand);
    mid_left.commit();
    expect_int(mid_left.height_duration_ms(), 100, "T=100 stays 100", __LINE__);
    expect_int(mid_left.deadline_ms(), 100, "deadline is 100", __LINE__);
    const MotionFrame x_done = mid_left.frame(80);
    expect(x_done.phase == MotionPhase::Resizing, "x finishing does not end the phase", __LINE__);
    expect_int(x_done.box.x, hand.x, "x is finished at 80", __LINE__);
    const MotionFrame at100 = mid_left.frame(100);
    expect(at100.phase == MotionPhase::Open, "100 ms settles", __LINE__);
    expect_int(at100.box.height, 401, "height arrives at 100", __LINE__);
}

void check_close_wins()
{
    const MotionBox box = box_at(40, -4, 220, 181);
    PopupMotion motion;
    motion.queue_open(box);
    motion.commit();
    motion.frame(40);
    PopupMotion twin;
    twin.queue_open(box);
    twin.commit();
    const MotionFrame sampled = twin.frame(40);

    MotionBox bigger = box;
    bigger.width = 400;
    bigger.height = 300;
    expect(motion.queue_size(bigger), "size queues before close", __LINE__);
    motion.queue_close();
    expect(!motion.queue_size(bigger), "close wins over size", __LINE__);
    expect(motion.commit(), "close commits", __LINE__);
    const MotionFrame closing = motion.frame(0);
    expect(closing.phase == MotionPhase::Closing, "close is closing", __LINE__);
    expect(closing.mapped, "close stays mapped", __LINE__);
    expect_int(closing.box.height, sampled.box.height, "close starts from the current height", __LINE__);
    expect_int(closing.box.width, box.width, "dropped size does not change width", __LINE__);
    expect(closing.box.height != bigger.height, "close does not adopt the size", __LINE__);
    const MotionFrame shut = motion.frame(140);
    expect(shut.phase == MotionPhase::Closed, "140 ms unmaps", __LINE__);
    expect(!shut.mapped, "close unmaps at the end", __LINE__);
    expect_int(shut.box.height, 1, "close ends at 1 px", __LINE__);

    PopupMotion again;
    settle_open(&again, box);
    again.queue_close();
    expect(again.commit(), "first close commits", __LINE__);
    again.queue_close();
    expect(!again.commit(), "second close is ignored", __LINE__);
    PopupMotion once;
    settle_open(&once, box);
    once.queue_close();
    once.commit();
    const MotionFrame left = again.frame(50);
    const MotionFrame right = once.frame(50);
    expect(left.phase == MotionPhase::Closing, "still closing", __LINE__);
    expect_int(left.box.height, right.box.height, "second close does not restart", __LINE__);
}

void check_handoff_cancels_close()
{
    const MotionBox box = box_at(40, -4, 220, 201);
    PopupMotion motion;
    settle_open(&motion, box);
    motion.queue_close();
    motion.commit();
    const MotionFrame mid = motion.frame(30);
    expect(mid.box.height > 2, "close has not snapped to 1", __LINE__);
    expect(mid.box.height != 1, "close is above 1 px", __LINE__);
    MotionBox hand = box;
    hand.x = box.x + 200;
    motion.queue_handoff(hand);
    expect(motion.commit(), "handoff cancels close", __LINE__);
    const MotionFrame held = motion.frame(0);
    expect(held.mapped, "handoff does not unmap", __LINE__);
    expect(held.phase == MotionPhase::Resizing, "cancelled close is not the close curve", __LINE__);
    expect_int(held.box.height, mid.box.height, "height stays where the close stopped", __LINE__);
    expect(held.box.height != 1, "handoff does not pass through 1 px", __LINE__);
    const MotionFrame done = motion.frame(80);
    expect(done.mapped, "still mapped at 80 ms", __LINE__);
    expect(done.phase == MotionPhase::Open, "cancelled close ends with the handoff", __LINE__);
    expect_int(done.box.x, hand.x, "x moves", __LINE__);
    expect_int(done.box.height, mid.box.height, "height does not restart", __LINE__);
}

void check_snap_and_resize()
{
    const MotionBox box = box_at(10, 20, 80, 100);
    PopupMotion snap;
    settle_open(&snap, box);
    MotionBox near = box;
    near.height = 102;
    expect(snap.queue_size(near), "2 px size queues", __LINE__);
    expect(snap.commit(), "2 px size commits", __LINE__);
    expect_int(snap.height_duration_ms(), 0, "2 px snaps", __LINE__);
    expect(snap.phase() == MotionPhase::Open, "snap does not resize", __LINE__);
    expect_int(snap.box().height, 102, "snap lands on 102", __LINE__);
    expect(!snap.running(), "snap is not a 120 ms motion", __LINE__);

    PopupMotion step;
    settle_open(&step, box);
    MotionBox next = box;
    next.height = 103;
    step.queue_size(next);
    step.commit();
    expect_int(step.height_duration_ms(), 120, "3 px uses the resize cap", __LINE__);
    const MotionFrame start = step.frame(0);
    expect(start.phase == MotionPhase::Resizing, "3 px is resizing", __LINE__);
    expect_int(start.box.height, 100, "resize starts at the current height", __LINE__);
    const MotionFrame end = step.frame(120);
    expect(end.phase == MotionPhase::Open, "120 ms settles the resize", __LINE__);
    expect_int(end.box.height, 103, "resize ends at 103", __LINE__);

    PopupMotion width;
    settle_open(&width, box);
    MotionBox wider = box;
    wider.width = 140;
    wider.x = 50;
    wider.y = 99;
    width.queue_size(wider);
    width.commit();
    expect_int(width.height_duration_ms(), 0, "unchanged height stays", __LINE__);
    expect_int(width.width_duration_ms(), 120, "width resize is 120 ms", __LINE__);
    const MotionFrame width0 = width.frame(0);
    expect_int(width0.box.width, 80, "width starts at the current value", __LINE__);
    expect_int(width0.box.y, 20, "requestSize does not move y", __LINE__);
    expect_int(width0.box.x, wider.x, "requestSize jumps x", __LINE__);
    const MotionFrame width120 = width.frame(120);
    expect_int(width120.box.width, 140, "width arrives", __LINE__);
    expect_int(width120.box.height, 100, "height stayed", __LINE__);
    expect_int(width120.box.y, 20, "y stayed", __LINE__);
}

void check_open_during_close()
{
    const MotionBox box = box_at(10, 20, 80, 201);
    PopupMotion motion;
    settle_open(&motion, box);
    motion.queue_close();
    motion.commit();
    const MotionFrame mid = motion.frame(40);
    MotionBox again = box;
    again.height = 360;
    motion.queue_open(again);
    expect(motion.commit(), "open during close commits", __LINE__);
    const MotionFrame restarted = motion.frame(0);
    expect(restarted.mapped, "open during close stays mapped", __LINE__);
    expect(restarted.phase == MotionPhase::Revealing, "open during close reveals", __LINE__);
    expect_int(restarted.box.height, mid.box.height, "reveal continues from the current height", __LINE__);
    expect(restarted.box.height != 1, "open during close does not start at 1 px", __LINE__);
    const MotionFrame opened = motion.frame(180);
    expect(opened.mapped, "reopen stays mapped", __LINE__);
    expect(opened.phase == MotionPhase::Open, "reopen settles", __LINE__);
    expect_int(opened.box.height, 360, "reopen reaches the new height", __LINE__);
}

void check_clamp_and_anchor()
{
    const ContentGrant low = clamp_content(0, 0, 2000, 1200);
    expect(!low.range_error, "zero is in range", __LINE__);
    expect(low.clamped, "zero rises to the minimum", __LINE__);
    expect_int(low.width, 48, "width minimum", __LINE__);
    expect_int(low.height, 48, "height minimum", __LINE__);
    expect_int(low.scale, 1, "scale is 1", __LINE__);

    const ContentGrant under = clamp_content(47, 47, 2000, 1200);
    expect(under.clamped && under.width == 48 && under.height == 48, "47 rises to 48", __LINE__);
    const ContentGrant exact = clamp_content(48, 48, 2000, 1200);
    expect(!exact.clamped && exact.width == 48 && exact.height == 48, "48 is unclamped", __LINE__);
    const ContentGrant wide = clamp_content(480, 320, 2000, 1200);
    expect(!wide.clamped && wide.width == 480 && wide.height == 320, "480 by 320 is unclamped", __LINE__);
    const ContentGrant over = clamp_content(481, 321, 2000, 1200);
    expect(over.clamped && over.width == 480 && over.height == 320, "481 cuts to 480", __LINE__);

    expect(clamp_content(NAN, 48, 2000, 1200).range_error, "NaN is a range error", __LINE__);
    expect(clamp_content(48, INFINITY, 2000, 1200).range_error, "infinity is a range error", __LINE__);
    expect(clamp_content(-1, 48, 2000, 1200).range_error, "negative width is a range error", __LINE__);
    expect(clamp_content(48, -1, 2000, 1200).range_error, "negative height is a range error", __LINE__);

    const ContentGrant short_output = clamp_content(80, 80, 2000, 20);
    expect(!short_output.range_error && short_output.clamped, "short output clamps", __LINE__);
    expect_int(short_output.height, 0, "output shorter than the bar has no content height", __LINE__);
    const ContentGrant almost = clamp_content(80, 80, 2000, 30);
    expect(!almost.range_error && almost.clamped && almost.height == 0, "height 30 is still short",
           __LINE__);

    const ContentGrant narrow = clamp_content(400, 400, 200, 100);
    expect(narrow.clamped, "narrow output clamps", __LINE__);
    expect_int(narrow.width, 160, "chrome fits the width", __LINE__);
    expect_int(narrow.height, 35, "chrome fits the height", __LINE__);

    const Outer outer = outer_for_content(48, 48);
    expect_int(outer.width, 72, "chrome width", __LINE__);
    expect_int(outer.height, 69, "chrome height", __LINE__);

    expect_int(popup_x(1920, 1280, 3180, 20, 200), 2992, "right clamp stays on the output", __LINE__);
    expect_int(popup_x(1920, 1280, 1920, 10, 200), 1928, "left clamp is the 8 px margin", __LINE__);
    expect_int(popup_y(200), 236, "4 px under the bar", __LINE__);
    expect_int(popup_y(-16), 20, "negative output y stays under that bar", __LINE__);
    expect_int(popup_x(-200, 800, -200, 10, 100), -192, "negative output x is not pinned to 8",
               __LINE__);
    expect_int(popup_y(-40), -4, "y can be negative", __LINE__);
}

} // namespace

int main()
{
    check_ease();
    check_open_and_cap();
    check_settled_handoff();
    check_reveal_interrupt();
    check_close_wins();
    check_handoff_cancels_close();
    check_snap_and_resize();
    check_open_during_close();
    check_clamp_and_anchor();
    if (g_failures != 0) {
        std::fprintf(stderr, "upquick: animate_test %d failed\n", g_failures);
        return 1;
    }
    std::printf("upquick: animate_test ok\n");
    return 0;
}
