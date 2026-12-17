#pragma once

#include <vector>

// The selected picture sits at the screen center, on a circle whose rightmost
// point is that center. Neighbors step by a fixed angle toward the upper-left
// and lower-left corners. A short list stays on the arc. Past either corner,
// further pictures share that corner's rectangle so the nearer one covers them.
inline constexpr double kArcStepDeg = 42.0;
inline constexpr double kArcCenterHeightRatio = 0.46;
inline constexpr double kArcFarScale = 0.55;
inline constexpr double kArcAspect = 16.0 / 9.0;

struct ArcCard {
    int index = 0;
    double x = 0;
    double y = 0;
    double w = 0;
    double h = 0;
    // Higher rank is painted later and wins a click.
    int rank = 0;
};

std::vector<ArcCard> place_background_arc(double screen_w, double screen_h, int count, int selected);

// The topmost card that contains the point, or -1.
int arc_card_at(const std::vector<ArcCard> &cards, double x, double y);
