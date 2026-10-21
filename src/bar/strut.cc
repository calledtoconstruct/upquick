#include "bar/strut.h"

static_assert(kBarHeightPx == 32, "24 pt at 96 DPI is 32 px");

DockGeometry dock_geometry(int output_x, int output_y, int output_width)
{
    DockGeometry geometry;
    geometry.x = output_x;
    geometry.y = output_y;
    geometry.width = output_width;
    geometry.height = kBarHeightPx;
    return geometry;
}

StrutPartial strut_partial(int output_x, int output_y, int output_width)
{
    StrutPartial strut;
    strut.top = output_y + kBarHeightPx;
    strut.top_start_x = output_x;
    strut.top_end_x = output_x + output_width - 1;
    return strut;
}

bool strut_is_one_edge(const StrutPartial &strut)
{
    if (strut.top != 0 && strut.bottom != 0)
        return false;
    if (strut.left != 0 && strut.right != 0)
        return false;
    return strut.left == 0 && strut.right == 0 && strut.bottom == 0;
}
