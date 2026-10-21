#pragma once

// Open, resize, and handoff use ease-out cubic. Close uses ease-in cubic.
inline double ease_out_cubic(double t)
{
    const double u = 1.0 - t;
    return 1.0 - u * u * u;
}

inline double ease_in_cubic(double t)
{
    return t * t * t;
}
