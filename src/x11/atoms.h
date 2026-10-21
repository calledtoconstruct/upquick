#pragma once

#include "bar/strut.h"

#include <xcb/xcb.h>

struct DockAtoms {
    xcb_atom_t window_type = XCB_ATOM_NONE;
    xcb_atom_t window_type_dock = XCB_ATOM_NONE;
    xcb_atom_t strut = XCB_ATOM_NONE;
    xcb_atom_t strut_partial = XCB_ATOM_NONE;
};

struct PopupAtoms {
    xcb_atom_t window_type = XCB_ATOM_NONE;
    xcb_atom_t window_type_popup_menu = XCB_ATOM_NONE;
};

DockAtoms intern_dock_atoms(xcb_connection_t *connection);
PopupAtoms intern_popup_atoms(xcb_connection_t *connection);

void set_wm_class(xcb_connection_t *connection, xcb_window_t window);
void set_surface_class(xcb_connection_t *connection, xcb_window_t window);
void set_dock_type(xcb_connection_t *connection, xcb_window_t window, const DockAtoms &atoms);
void set_popup_menu_type(xcb_connection_t *connection, xcb_window_t window, const PopupAtoms &atoms);
void set_strut(xcb_connection_t *connection, xcb_window_t window, const DockAtoms &atoms,
               const StrutPartial &strut);
void delete_strut(xcb_connection_t *connection, xcb_window_t window, const DockAtoms &atoms);
void clear_override_redirect(xcb_connection_t *connection, xcb_window_t window);
void set_override_redirect(xcb_connection_t *connection, xcb_window_t window);
void configure_dock_window(xcb_connection_t *connection, xcb_window_t window,
                           const DockGeometry &geometry);
