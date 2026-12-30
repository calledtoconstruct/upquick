#pragma once

#include <vector>

// Past either corner, further pictures share that corner's rectangle so the nearer one covers them.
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
    int rank = 0;
};

std::vector<ArcCard> place_background_arc(double screen_w, double screen_h, int count, int selected);

int arc_card_at(const std::vector<ArcCard> &cards, double x, double y);
