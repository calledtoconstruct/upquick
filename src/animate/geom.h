#pragma once

#include "bar/strut.h"

#include <string>
#include <vector>

// Physical pixels. Scale is 1, so logical content pixels match these.
inline constexpr int kGapPx = 4;
inline constexpr int kMarginPx = 8;
inline constexpr int kPadPx = 8;
inline constexpr int kAccentPx = 1;
inline constexpr int kShadowPx = 4;
inline constexpr int kMinContentPx = 48;
inline constexpr int kMaxContentW = 480;
inline constexpr int kMaxContentH = 320;

// Shadow on the left, padding, content, padding, shadow on the right.
inline constexpr int kChromeLeft = kShadowPx + kPadPx;
inline constexpr int kChromeRight = kPadPx + kShadowPx;
// Padding, then the 1 px accent on the top of the content, then content, padding, bottom shadow.
inline constexpr int kChromeTop = kPadPx + kAccentPx;
inline constexpr int kChromeBottom = kPadPx + kShadowPx;
inline constexpr int kChromeW = kChromeLeft + kChromeRight;
inline constexpr int kChromeH = kChromeTop + kChromeBottom;

struct ContentGrant {
    bool range_error = false;
    int width = 0;
    int height = 0;
    bool clamped = false;
    int scale = 1;
};

struct Outer {
    int width = 1;
    int height = 1;
};

struct ModuleSpan {
    std::string id;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

struct PopupPlace {
    int output_x = 0;
    int output_y = 0;
    int output_width = 0;
    int output_height = 0;
    std::vector<ModuleSpan> modules;
};

// Non-finite or negative is a range error. Otherwise clamp, then shrink so chrome fits.
ContentGrant clamp_content(double width, double height, int output_width, int output_height);

Outer outer_for_content(int content_width, int content_height);

// y is the bar bottom plus the 4 px gap. It does not depend on the module.
int popup_y(int output_y);

// Centered on the module, then clamped inside the output's 8 px margin.
int popup_x(int output_x, int output_width, int module_x, int module_width, int outer_width);
