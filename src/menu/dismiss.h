#pragma once

// Wheel buttons 4 through 7 do not close the menu.
bool menu_outside_press(unsigned detail, unsigned event_window, unsigned menu_window,
                        int x, int y, int width, int height);
