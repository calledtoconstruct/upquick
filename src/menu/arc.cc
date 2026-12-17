#include "menu/arc.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr double kPi = 3.14159265358979323846;

double corner_limit(double screen_w, double screen_h)
{
    const double cx = screen_w / 2.0;
    const double cy = screen_h / 2.0;
    const double radius = screen_h / 2.0;
    const double ox = cx - radius;
    return std::abs(std::atan2(0.0 - cy, 0.0 - ox));
}

} // namespace

std::vector<ArcCard> place_background_arc(double screen_w, double screen_h, int count, int selected)
{
    std::vector<ArcCard> cards;
    if (!(screen_w >= 2.0) || !(screen_h >= 2.0) || count <= 0)
        return cards;
    if (selected < 0)
        selected = 0;
    if (selected >= count)
        selected = count - 1;
    const double cx = screen_w / 2.0;
    const double cy = screen_h / 2.0;
    const double radius = screen_h / 2.0;
    const double ox = cx - radius;
    const double oy = cy;
    const double limit = corner_limit(screen_w, screen_h);
    const double step = kArcStepDeg * kPi / 180.0;
    const double center_h = screen_h * kArcCenterHeightRatio;
    cards.resize(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        const int offset = i - selected;
        double theta = offset * step;
        if (theta > limit)
            theta = limit;
        else if (theta < -limit)
            theta = -limit;
        const double px = ox + radius * std::cos(theta);
        const double py = oy + radius * std::sin(theta);
        const double span = limit > 0.0 ? std::min(1.0, std::abs(theta) / limit) : 0.0;
        const double scale = 1.0 - (1.0 - kArcFarScale) * span;
        const double height = center_h * scale;
        const double width = height * kArcAspect;
        ArcCard card;
        card.index = i;
        card.w = width;
        card.h = height;
        card.x = px - width / 2.0;
        card.y = py - height / 2.0;
        card.rank = -std::abs(offset);
        cards[static_cast<std::size_t>(i)] = card;
    }
    return cards;
}

int arc_card_at(const std::vector<ArcCard> &cards, double x, double y)
{
    int found = -1;
    int rank = 0;
    bool any = false;
    for (const ArcCard &card : cards) {
        if (x < card.x || y < card.y || x >= card.x + card.w || y >= card.y + card.h)
            continue;
        if (!any || card.rank > rank) {
            any = true;
            rank = card.rank;
            found = card.index;
        }
    }
    return found;
}
