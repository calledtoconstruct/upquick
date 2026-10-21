#include "x11/atoms.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace {

xcb_atom_t intern_atom(xcb_connection_t *connection, const char *name)
{
    const xcb_intern_atom_cookie_t cookie = xcb_intern_atom(
        connection, 0, static_cast<uint16_t>(std::strlen(name)), name);
    xcb_intern_atom_reply_t *reply = xcb_intern_atom_reply(connection, cookie, nullptr);
    if (reply == nullptr)
        return XCB_ATOM_NONE;
    const xcb_atom_t atom = reply->atom;
    free(reply);
    return atom;
}

uint32_t card32(int value)
{
    return static_cast<uint32_t>(static_cast<int32_t>(value));
}

} // namespace

DockAtoms intern_dock_atoms(xcb_connection_t *connection)
{
    DockAtoms atoms;
    atoms.window_type = intern_atom(connection, "_NET_WM_WINDOW_TYPE");
    atoms.window_type_dock = intern_atom(connection, "_NET_WM_WINDOW_TYPE_DOCK");
    atoms.strut = intern_atom(connection, "_NET_WM_STRUT");
    atoms.strut_partial = intern_atom(connection, "_NET_WM_STRUT_PARTIAL");
    return atoms;
}

void set_wm_class(xcb_connection_t *connection, xcb_window_t window)
{
    // Instance upquick, class UpQuickBar. Two NUL-terminated strings.
    const char wm_class[] = "upquick\0UpQuickBar";
    xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, XCB_ATOM_WM_CLASS,
                        XCB_ATOM_STRING, 8, sizeof(wm_class), wm_class);
}

PopupAtoms intern_popup_atoms(xcb_connection_t *connection)
{
    PopupAtoms atoms;
    atoms.window_type = intern_atom(connection, "_NET_WM_WINDOW_TYPE");
    atoms.window_type_popup_menu = intern_atom(connection, "_NET_WM_WINDOW_TYPE_POPUP_MENU");
    return atoms;
}

void set_surface_class(xcb_connection_t *connection, xcb_window_t window)
{
    // Instance upquick, class UpQuickSurface. Two NUL-terminated strings, same as the bar.
    const char wm_class[] = "upquick\0UpQuickSurface";
    xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, XCB_ATOM_WM_CLASS,
                        XCB_ATOM_STRING, 8, sizeof(wm_class), wm_class);
}

void set_popup_menu_type(xcb_connection_t *connection, xcb_window_t window, const PopupAtoms &atoms)
{
    if (atoms.window_type == XCB_ATOM_NONE || atoms.window_type_popup_menu == XCB_ATOM_NONE)
        return;
    xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, atoms.window_type, XCB_ATOM_ATOM,
                        32, 1, &atoms.window_type_popup_menu);
}

void set_dock_type(xcb_connection_t *connection, xcb_window_t window, const DockAtoms &atoms)
{
    if (atoms.window_type == XCB_ATOM_NONE || atoms.window_type_dock == XCB_ATOM_NONE)
        return;
    xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, atoms.window_type,
                        XCB_ATOM_ATOM, 32, 1, &atoms.window_type_dock);
}

void set_strut(xcb_connection_t *connection, xcb_window_t window, const DockAtoms &atoms,
               const StrutPartial &strut)
{
    if (!strut_is_one_edge(strut))
        return;
    const uint32_t widths[4] = {
        card32(strut.left),
        card32(strut.right),
        card32(strut.top),
        card32(strut.bottom),
    };
    // top may be negative when output.y is. CARD32 carries the int32 bits.
    const uint32_t partial[12] = {
        widths[0],
        widths[1],
        widths[2],
        widths[3],
        card32(strut.left_start_y),
        card32(strut.left_end_y),
        card32(strut.right_start_y),
        card32(strut.right_end_y),
        card32(strut.top_start_x),
        card32(strut.top_end_x),
        card32(strut.bottom_start_x),
        card32(strut.bottom_end_x),
    };
    if (atoms.strut != XCB_ATOM_NONE) {
        xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, atoms.strut,
                            XCB_ATOM_CARDINAL, 32, 4, widths);
    }
    if (atoms.strut_partial != XCB_ATOM_NONE) {
        xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, atoms.strut_partial,
                            XCB_ATOM_CARDINAL, 32, 12, partial);
    }
}

void delete_strut(xcb_connection_t *connection, xcb_window_t window, const DockAtoms &atoms)
{
    if (atoms.strut != XCB_ATOM_NONE)
        xcb_delete_property(connection, window, atoms.strut);
    if (atoms.strut_partial != XCB_ATOM_NONE)
        xcb_delete_property(connection, window, atoms.strut_partial);
}

void clear_override_redirect(xcb_connection_t *connection, xcb_window_t window)
{
    const uint32_t value = 0;
    xcb_change_window_attributes(connection, window, XCB_CW_OVERRIDE_REDIRECT, &value);
}

void set_override_redirect(xcb_connection_t *connection, xcb_window_t window)
{
    const uint32_t value = 1;
    xcb_change_window_attributes(connection, window, XCB_CW_OVERRIDE_REDIRECT, &value);
}

void configure_dock_window(xcb_connection_t *connection, xcb_window_t window,
                           const DockGeometry &geometry)
{
    const uint32_t values[4] = {
        card32(geometry.x),
        card32(geometry.y),
        card32(geometry.width),
        card32(geometry.height),
    };
    const uint16_t mask = XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y | XCB_CONFIG_WINDOW_WIDTH
        | XCB_CONFIG_WINDOW_HEIGHT;
    xcb_configure_window(connection, window, mask, values);
}
