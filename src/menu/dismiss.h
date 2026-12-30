#pragma once

// True when a button press outside the menu should close it and be consumed.
// A pointer grab reports that press on the menu window, with coordinates
// outside the menu. Wheel buttons 4 through 7 do not close the menu.
bool menu_outside_press(unsigned detail, unsigned event_window, unsigned menu_window,
                        int x, int y, int width, int height);
