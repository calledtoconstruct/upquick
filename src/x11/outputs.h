#pragma once

#include "bar/placement.h"

#include <vector>

#include <xcb/xcb.h>

int screen_number_from_display(const char *display);
xcb_window_t root_window(xcb_connection_t *connection, int screen_number);
int randr_event_base(xcb_connection_t *connection);
void select_randr_input(xcb_connection_t *connection, xcb_window_t root);
std::vector<Output> randr_outputs(xcb_connection_t *connection, xcb_window_t root);
