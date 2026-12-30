#include "menu/dismiss.h"

bool menu_outside_press(unsigned detail, unsigned event_window, unsigned menu_window,
                        int x, int y, int width, int height)
{
    if (detail >= 4 && detail <= 7)
        return false;
    if (event_window != menu_window)
        return true;
    return x < 0 || y < 0 || x >= width || y >= height;
}
