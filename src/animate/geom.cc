#include "animate/geom.h"

#include <algorithm>
#include <cmath>

namespace {

int non_negative(int value)
{
    return value > 0 ? value : 0;
}

int round_axis(double value)
{
    if (value > 1000000.0)
        return 1000000;
    return static_cast<int>(std::lround(value));
}

} // namespace

ContentGrant clamp_content(double width, double height, int output_width, int output_height)
{
    ContentGrant grant;
    if (!std::isfinite(width) || !std::isfinite(height) || width < 0.0 || height < 0.0) {
        grant.range_error = true;
        return grant;
    }

    int w = round_axis(width);
    int h = round_axis(height);
    bool clamped = false;
    if (w < kMinContentPx) {
        w = kMinContentPx;
        clamped = true;
    }
    if (h < kMinContentPx) {
        h = kMinContentPx;
        clamped = true;
    }

    const int avail_w = non_negative(output_width - 2 * kMarginPx);
    const int avail_h = non_negative(output_height - kBarHeightPx - kGapPx - kMarginPx);
    const int max_w = std::min(kMaxContentW, avail_w);
    const int max_h = std::min(kMaxContentH, avail_h);
    if (w > max_w) {
        w = max_w;
        clamped = true;
    }
    if (h > max_h) {
        h = max_h;
        clamped = true;
    }

    // Chrome is outside the content. Cut again so the outer window stays in the margin.
    const int fit_w = non_negative(avail_w - kChromeW);
    const int fit_h = non_negative(avail_h - kChromeH);
    if (w > fit_w) {
        w = fit_w;
        clamped = true;
    }
    if (h > fit_h) {
        h = fit_h;
        clamped = true;
    }

    grant.width = w;
    grant.height = h;
    grant.clamped = clamped;
    grant.scale = 1;
    return grant;
}

Outer outer_for_content(int content_width, int content_height)
{
    Outer outer;
    outer.width = std::max(1, content_width + kChromeW);
    outer.height = std::max(1, content_height + kChromeH);
    return outer;
}

int popup_y(int output_y)
{
    return output_y + kBarHeightPx + kGapPx;
}

int popup_x(int output_x, int output_width, int module_x, int module_width, int outer_width)
{
    const int min_x = output_x + kMarginPx;
    const int max_x = output_x + output_width - kMarginPx - outer_width;
    const int center = module_x + module_width / 2 - outer_width / 2;
    if (max_x < min_x)
        return min_x;
    if (center < min_x)
        return min_x;
    if (center > max_x)
        return max_x;
    return center;
}
