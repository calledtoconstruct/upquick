#pragma once

// 24 pt at 96 DPI. One height, not a second reserved strip.
inline constexpr int kPointSize = 24;
inline constexpr int kDpi = 96;
inline constexpr int kBarHeightPx = kPointSize * kDpi / 72;

struct DockGeometry {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = kBarHeightPx;
};

// EWMH order: four widths, then the partial ranges.
struct StrutPartial {
    int left = 0;
    int right = 0;
    int top = 0;
    int bottom = 0;
    int left_start_y = 0;
    int left_end_y = 0;
    int right_start_y = 0;
    int right_end_y = 0;
    int top_start_x = 0;
    int top_end_x = 0;
    int bottom_start_x = 0;
    int bottom_end_x = 0;
};

// Dock rectangle on one output. Does not open a display.
DockGeometry dock_geometry(int output_x, int output_y, int output_width);

// Top is output_y + 32, including when output_y is negative or not zero.
// The x range is that output. Other edges stay 0.
StrutPartial strut_partial(int output_x, int output_y, int output_width);

// False when top and bottom are both set, or left and right are both set.
bool strut_is_one_edge(const StrutPartial &strut);
